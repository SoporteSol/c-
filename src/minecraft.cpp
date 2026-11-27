#define NOMINMAX
#define IMGUI_DEFINE_MATH_OPERATORS
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <tchar.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <unordered_map>
#include <vector>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

// ============================================================
// Matemáticas 3D portables
// ============================================================
struct Vec2 {
    float x = 0.0f, y = 0.0f;
};

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    Vec3() = default;
    Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
};

struct Vec4 {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 0.0f;
};

inline float Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

inline Vec3 Normalize(const Vec3& v) {
    float lenSq = Dot(v, v);
    if (lenSq < 1e-8f) return {0.0f, 0.0f, 0.0f};
    float inv = 1.0f / sqrtf(lenSq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

struct alignas(16) Mat4 {
    float m[4][4]{};

    static Mat4 Identity() {
        Mat4 r;
        r.m[0][0] = r.m[1][1] = r.m[2][2] = r.m[3][3] = 1.0f;
        return r;
    }

    static Mat4 Scaling(float sx, float sy, float sz) {
        Mat4 r;
        r.m[0][0] = sx; r.m[1][1] = sy; r.m[2][2] = sz; r.m[3][3] = 1.0f;
        return r;
    }

    static Mat4 Translation(float tx, float ty, float tz) {
        Mat4 r = Identity();
        r.m[3][0] = tx; r.m[3][1] = ty; r.m[3][2] = tz;
        return r;
    }

    static Mat4 LookToLH(const Vec3& eye, const Vec3& dir, const Vec3& up) {
        Vec3 zaxis = Normalize(dir);
        Vec3 xaxis = Normalize(Cross(up, zaxis));
        Vec3 yaxis = Cross(zaxis, xaxis);

        Mat4 r = Identity();
        r.m[0][0] = xaxis.x; r.m[1][0] = xaxis.y; r.m[2][0] = xaxis.z; r.m[3][0] = -Dot(xaxis, eye);
        r.m[0][1] = yaxis.x; r.m[1][1] = yaxis.y; r.m[2][1] = yaxis.z; r.m[3][1] = -Dot(yaxis, eye);
        r.m[0][2] = zaxis.x; r.m[1][2] = zaxis.y; r.m[2][2] = zaxis.z; r.m[3][2] = -Dot(zaxis, eye);
        return r;
    }

    static Mat4 PerspectiveFovLH(float fovRad, float aspect, float zn, float zf) {
        Mat4 r;
        float yScale = 1.0f / tanf(fovRad * 0.5f);
        float xScale = yScale / aspect;
        r.m[0][0] = xScale;
        r.m[1][1] = yScale;
        r.m[2][2] = zf / (zf - zn);
        r.m[2][3] = 1.0f;
        r.m[3][2] = (-zn * zf) / (zf - zn);
        return r;
    }

    Mat4 operator*(const Mat4& o) const {
        Mat4 r;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                r.m[i][j] = m[i][0] * o.m[0][j] + m[i][1] * o.m[1][j] + m[i][2] * o.m[2][j] + m[i][3] * o.m[3][j];
        return r;
    }

    Mat4 Transpose() const {
        Mat4 r;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                r.m[i][j] = m[j][i];
        return r;
    }

    Vec4 TransformPoint(const Vec3& p) const {
        return {
            p.x * m[0][0] + p.y * m[1][0] + p.z * m[2][0] + m[3][0],
            p.x * m[0][1] + p.y * m[1][1] + p.z * m[2][1] + m[3][1],
            p.x * m[0][2] + p.y * m[1][2] + p.z * m[2][2] + m[3][2],
            p.x * m[0][3] + p.y * m[1][3] + p.z * m[2][3] + m[3][3]
        };
    }
};

// ============================================================
// Ruido procedural determinista para terreno infinito
// ============================================================
inline uint32_t Hash2D(int x, int z, uint32_t seed) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(z) * 668265263u + seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

inline float HashFloat(int x, int z, uint32_t seed) {
    return static_cast<float>(Hash2D(x, z, seed) & 0x00FFFFFFu) / 16777215.0f;
}

inline float SmoothLerp(float a, float b, float t) {
    float s = t * t * (3.0f - 2.0f * t);
    return a + (b - a) * s;
}

float ValueNoise2D(float x, float z, uint32_t seed) {
    int xi = static_cast<int>(floorf(x));
    int zi = static_cast<int>(floorf(z));
    float xf = x - xi;
    float zf = z - zi;

    float v00 = HashFloat(xi,     zi,     seed);
    float v10 = HashFloat(xi + 1, zi,     seed);
    float v01 = HashFloat(xi,     zi + 1, seed);
    float v11 = HashFloat(xi + 1, zi + 1, seed);

    float i1 = SmoothLerp(v00, v10, xf);
    float i2 = SmoothLerp(v01, v11, xf);
    return SmoothLerp(i1, i2, zf);
}

float Fbm2D(float x, float z, uint32_t seed, int octaves = 4) {
    float sum = 0.0f, amp = 0.5f, freq = 1.0f, norm = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        sum += ValueNoise2D(x * freq, z * freq, seed + static_cast<uint32_t>(i * 97)) * amp;
        norm += amp;
        amp *= 0.5f;
        freq *= 2.03f;
    }
    return sum / norm;
}

// ============================================================
// DirectX 11 Resources
// ============================================================
ID3D11Device*             g_pd3dDevice           = nullptr;
ID3D11DeviceContext*      g_pd3dDeviceContext    = nullptr;
IDXGISwapChain*           g_pSwapChain           = nullptr;
ID3D11RenderTargetView*   g_mainRenderTargetView = nullptr;

ID3D11Texture2D*          g_sceneTex             = nullptr;
ID3D11RenderTargetView*   g_sceneRTV             = nullptr;
ID3D11ShaderResourceView* g_sceneSRV             = nullptr;
ID3D11Texture2D*          g_depthStencilBuffer   = nullptr;
ID3D11DepthStencilView*   g_depthStencilView     = nullptr;

ID3D11Texture2D*          g_reflectTex           = nullptr;
ID3D11RenderTargetView*   g_reflectRTV           = nullptr;
ID3D11ShaderResourceView* g_reflectSRV           = nullptr;
ID3D11Texture2D*          g_reflectDepthBuf      = nullptr;
ID3D11DepthStencilView*   g_reflectDepthDSV      = nullptr;

ID3D11DepthStencilState*  g_depthDefaultState    = nullptr;
ID3D11DepthStencilState*  g_depthReadOnlyState   = nullptr;
ID3D11DepthStencilState*  g_depthDisabledState   = nullptr;
ID3D11RasterizerState*    g_rasterSolid          = nullptr;
ID3D11RasterizerState*    g_rasterNoCull         = nullptr;
ID3D11RasterizerState*    g_rasterWire           = nullptr;
ID3D11BlendState*         g_blendAlpha           = nullptr;
ID3D11SamplerState*       g_samplerLinear        = nullptr;

ID3D11VertexShader*       g_vsVoxel              = nullptr;
ID3D11PixelShader*        g_psVoxel              = nullptr;
ID3D11PixelShader*        g_psWater              = nullptr;
ID3D11VertexShader*       g_vsScreen             = nullptr;
ID3D11PixelShader*        g_psSky                = nullptr;
ID3D11PixelShader*        g_psPost               = nullptr;
ID3D11InputLayout*        g_inputLayout          = nullptr;
ID3D11Buffer*             g_voxelCB              = nullptr;
ID3D11Buffer*             g_postCB               = nullptr;

ID3D11Buffer*             g_animalVB             = nullptr;
ID3D11Buffer*             g_animalIB             = nullptr;
constexpr UINT            g_animalMaxVerts       = 12000;
constexpr UINT            g_animalMaxIndices     = 18000;

ID3D11Buffer*             g_unitCubeVB           = nullptr;
ID3D11Buffer*             g_unitCubeIB           = nullptr;

bool  g_SwapChainOccluded = false;
UINT  g_ResizeWidth       = 0;
UINT  g_ResizeHeight      = 0;
UINT  g_ScreenWidth       = 1280;
UINT  g_ScreenHeight      = 720;
int   g_MouseWheelDelta   = 0;

struct VoxelVertex {
    Vec3  pos;
    Vec3  normal;
    Vec4  color; // rgb = tint, a = baked AO
    Vec2  uv;
    float matId;
};

struct alignas(16) VoxelCB {
    Mat4  world;
    Mat4  viewProj;
    Mat4  reflViewProj;
    Vec4  sunDir;
    Vec4  sunColor;
    Vec4  skyHorizon;
    Vec4  skyZenith;
    Vec4  camPos;
    float waterY;
    float clipAboveWater;
    float timeSec;
    float fogDist;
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
    float underwater;
};

// ============================================================
// HLSL SHADERS
// ============================================================
const char* kVoxelShaders = R"(
cbuffer CB : register(b0) {
    matrix World;
    matrix ViewProj;
    matrix ReflViewProj;
    float4 SunDir;
    float4 SunColor;
    float4 SkyHorizon;
    float4 SkyZenith;
    float4 CamPos;
    float  WaterY;
    float  ClipAboveWater;
    float  TimeSec;
    float  FogDist;
};

Texture2D ReflectTex : register(t0);
SamplerState LinearSamp : register(s0);

struct VS_IN {
    float3 pos   : POSITION;
    float3 norm  : NORMAL;
    float4 col   : COLOR;
    float2 uv    : TEXCOORD0;
    float  matId : TEXCOORD1;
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

PS_IN VS(VS_IN input) {
    PS_IN output;
    float3 p = input.pos;
    if (input.matId >= 8.5f && input.matId <= 11.5f && input.uv.y < 0.5f) {
        float sway = sin(TimeSec * 2.4f + p.x * 0.7f + p.z * 0.5f) * 0.08f;
        p.x += sway;
        p.z += sway * 0.6f;
    }
    float4 wp = mul(float4(p, 1.0f), World);
    output.worldPos = wp.xyz;
    output.pos = mul(wp, ViewProj);
    output.worldNorm = normalize(mul(input.norm, (float3x3)World));
    output.col = input.col;
    output.uv = input.uv;
    output.matId = input.matId;
    return output;
}

float4 PS_Voxel(PS_IN input) : SV_TARGET {
    if (ClipAboveWater > 0.5f && input.worldPos.y < WaterY - 0.08f) discard;

    float2 pix = floor(input.uv * 16.0f);
    float grain = hash12(pix + floor(input.worldPos.xz) * 0.13f);
    float3 albedo = input.col.rgb;
    float ao = input.col.a;
    int m = (int)(input.matId + 0.5f);

    if (m == 0) {
        albedo *= (0.86f + grain * 0.28f);
    } else if (m == 1) {
        float border = 0.22f + hash12(float2(pix.x, 7.0f)) * 0.16f;
        if (input.uv.y < border) {
            albedo = float3(0.28f, 0.56f, 0.21f) * (0.88f + grain * 0.24f);
        } else {
            albedo = float3(0.45f, 0.30f, 0.19f) * (0.84f + grain * 0.30f);
        }
    } else if (m == 2) {
        albedo *= (0.84f + grain * 0.30f);
    } else if (m == 3) {
        float stripe = hash12(float2(floor(pix.x * 0.5f), floor(pix.y * 0.5f)));
        albedo *= (0.80f + grain * 0.18f + stripe * 0.16f);
    } else if (m == 4) {
        float bark = hash12(float2(pix.x, floor(pix.y * 0.25f)));
        albedo *= (0.78f + bark * 0.36f);
    } else if (m == 5) {
        if (grain < 0.12f) discard;
        albedo *= (0.78f + grain * 0.38f);
    } else if (m == 6) {
        albedo *= (0.90f + grain * 0.18f);
    } else if (m == 7) {
        albedo *= (0.94f + grain * 0.10f);
    } else if (m == 8) {
        albedo *= (0.90f + grain * 0.22f);
    } else if (m == 9) {
        float blade = sin(pix.x * 1.45f) * 0.5f + 0.5f;
        float heightLim = 0.25f + blade * 0.65f;
        if ((1.0f - input.uv.y) > heightLim || abs(frac(input.uv.x * 5.0f) - 0.5f) > 0.26f) discard;
        albedo = lerp(float3(0.22f, 0.48f, 0.16f), float3(0.46f, 0.72f, 0.26f), 1.0f - input.uv.y);
    } else if (m == 10 || m == 11) {
        float2 d = input.uv - float2(0.5f, 0.32f);
        float stem = (abs(input.uv.x - 0.5f) < 0.06f && input.uv.y > 0.35f) ? 1.0f : 0.0f;
        float petal = (length(d) < 0.17f) ? 1.0f : 0.0f;
        if (stem < 0.5f && petal < 0.5f) discard;
        if (petal > 0.5f) {
            albedo = (length(d) < 0.06f) ? float3(1.0f, 0.85f, 0.2f) : ((m == 10) ? float3(0.98f, 0.98f, 0.95f) : float3(0.95f, 0.22f, 0.25f));
        } else {
            albedo = float3(0.22f, 0.52f, 0.18f);
        }
    }

    float3 N = normalize(input.worldNorm);
    float3 L = normalize(SunDir.xyz);
    float3 V = normalize(CamPos.xyz - input.worldPos);

    float ndotl = (m >= 9 && m <= 11) ? 0.85f : max(dot(N, L), 0.0f);
    float3 amb = lerp(SkyHorizon.rgb * 0.38f, SkyZenith.rgb * 0.55f, N.y * 0.5f + 0.5f);
    float3 lit = albedo * (amb + SunColor.rgb * ndotl * 1.08f) * ao;

    if (input.worldPos.y < WaterY) {
        float depth = saturate((WaterY - input.worldPos.y) / 7.5f);
        float c1 = sin(input.worldPos.x * 3.1f + TimeSec * 2.2f + sin(input.worldPos.z * 2.3f - TimeSec * 1.7f));
        float c2 = cos(input.worldPos.z * 3.5f - TimeSec * 1.9f + cos(input.worldPos.x * 2.1f + TimeSec * 1.5f));
        float caustics = pow(saturate((c1 * c2) * 0.5f + 0.5f), 4.0f) * (1.0f - depth * 0.65f);
        lit += SunColor.rgb * caustics * 0.42f;
        float3 waterAbsorb = float3(0.05f, 0.22f, 0.30f);
        lit = lerp(lit, waterAbsorb, depth * 0.68f);
    }

    float dist = length(input.worldPos - CamPos.xyz);
    float fog = saturate((dist - FogDist * 0.32f) / (FogDist * 0.72f));
    float sunAlign = pow(max(dot(-V, L), 0.0f), 4.0f);
    float3 fogCol = lerp(SkyHorizon.rgb, SunColor.rgb * 1.05f, sunAlign * 0.55f);
    lit = lerp(lit, fogCol, fog * fog * 0.86f);

    return float4(lit, 1.0f);
}

float4 PS_Water(PS_IN input) : SV_TARGET {
    float3 wp = input.worldPos;
    float3 V = normalize(CamPos.xyz - wp);
    float3 L = normalize(SunDir.xyz);

    float2 p = wp.xz;
    float w1 = sin(p.x * 1.6f + p.y * 0.9f + TimeSec * 1.7f);
    float w2 = cos(p.x * 2.9f - p.y * 2.4f - TimeSec * 2.1f);
    float w3 = sin(p.x * 5.2f + p.y * 4.7f + TimeSec * 2.8f) * 0.45f;
    float w4 = cos(p.x * 9.1f - p.y * 7.8f + TimeSec * 3.4f) * 0.25f;

    float nx = (w1 * 0.35f + w2 * 0.30f + w3 * 0.22f + w4 * 0.18f) * 0.085f;
    float nz = (w2 * 0.35f - w1 * 0.28f + w4 * 0.24f - w3 * 0.18f) * 0.085f;
    float3 N = normalize(float3(nx, 1.0f, nz));
    if (CamPos.y < WaterY) N = -N;

    float4 reflClip = mul(float4(wp, 1.0f), ReflViewProj);
    float2 reflUV = float2(reflClip.x / reflClip.w * 0.5f + 0.5f, 0.5f - reflClip.y / reflClip.w * 0.5f);
    float2 distortUV = saturate(reflUV + float2(N.x, N.z) * 0.065f);
    float3 reflCol = (CamPos.y >= WaterY) ? ReflectTex.Sample(LinearSamp, distortUV).rgb : float3(0.08f, 0.28f, 0.38f);

    float ndotv = max(dot(N, V), 0.0f);
    float fresnel = saturate(0.06f + 0.94f * pow(1.0f - ndotv, 3.6f));

    float3 H = normalize(L + V);
    float specSharp = pow(max(dot(N, H), 0.0f), 260.0f) * 2.8f;
    float specBroad = pow(max(dot(N, H), 0.0f), 24.0f) * 0.22f;
    float3 sunGlint = SunColor.rgb * (specSharp + specBroad);

    float3 shallowTint = float3(0.06f, 0.24f, 0.30f);
    float3 col = lerp(shallowTint, reflCol, saturate(fresnel * 0.92f + 0.15f)) + sunGlint;

    float dist = length(wp - CamPos.xyz);
    float fog = saturate((dist - FogDist * 0.32f) / (FogDist * 0.72f));
    float sunAlign = pow(max(dot(-V, L), 0.0f), 4.0f);
    float3 fogCol = lerp(SkyHorizon.rgb, SunColor.rgb * 1.05f, sunAlign * 0.55f);
    col = lerp(col, fogCol, fog * fog * 0.86f);

    float alpha = saturate(lerp(0.36f, 0.94f, fresnel) + fog * 0.45f);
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
    float  Underwater;
};

Texture2D SceneTex : register(t0);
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
    float3 sky = lerp(SkyHorizon.rgb, SkyZenith.rgb, pow(h, 0.62f));

    float sunAlign = max(dot(rayDir, L), 0.0f);
    sky += SunColor.rgb * pow(sunAlign, 10.0f) * 0.52f;
    sky += SunColor.rgb * smoothstep(0.9965f, 0.9992f, sunAlign) * 2.2f;

    if (rayDir.y > 0.015f) {
        float2 cloudUV = (rayDir.xz / (rayDir.y + 0.16f)) * 0.42f + float2(TimeSec * 0.012f, TimeSec * 0.005f);
        float c = cloudFbm(cloudUV);
        float density = smoothstep(0.46f, 0.78f, c) * smoothstep(0.015f, 0.22f, rayDir.y);
        float cLight = cloudFbm(cloudUV + L.xz * 0.14f);
        float shade = saturate(0.55f + (c - cLight) * 1.8f);

        float3 cloudLit = lerp(SkyHorizon.rgb * 0.72f, float3(1.0f, 0.97f, 0.92f) * (0.75f + SunColor.rgb * 0.35f), shade);
        cloudLit += SunColor.rgb * pow(sunAlign, 6.0f) * 0.45f;
        sky = lerp(sky, cloudLit, density * 0.88f);
    }

    return float4(sky, 1.0f);
}

float4 PS_Post(VS_OUT input) : SV_TARGET {
    float2 uv = input.uv;
    if (Underwater > 0.5f) {
        uv.x += sin(uv.y * 18.0f + TimeSec * 3.5f) * 0.0035f;
        uv.y += cos(uv.x * 16.0f + TimeSec * 2.9f) * 0.0035f;
    }

    float3 col = SceneTex.Sample(LinearSamp, saturate(uv)).rgb;

    if (SunScreenUV.z > 0.5f && Underwater < 0.5f && SunScreenUV.w > 0.01f) {
        float2 delta = (uv - SunScreenUV.xy) * (1.0f / 18.0f) * 0.85f;
        float2 suv = uv;
        float decay = 1.0f;
        float3 rays = float3(0, 0, 0);
        [unroll]
        for (int i = 0; i < 18; ++i) {
            suv -= delta;
            float3 s = SceneTex.Sample(LinearSamp, saturate(suv)).rgb;
            float lum = dot(s, float3(0.299f, 0.587f, 0.114f));
            rays += s * smoothstep(0.82f, 1.25f, lum) * decay * 0.036f;
            decay *= 0.94f;
        }
        col += rays * SunScreenUV.w * SunColor.rgb;
    }

    if (Underwater > 0.5f) {
        col = lerp(col * float3(0.55f, 0.82f, 0.95f), float3(0.04f, 0.24f, 0.34f), 0.38f);
    }

    float3 x = col * 1.05f;
    float3 mapped = (x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f);
    return float4(saturate(mapped), 1.0f);
}
)";

// ============================================================
// Mundo Infinito Autogenerable por Chunks (16 x 40 x 16)
// ============================================================
constexpr int   kChunkSize   = 16;
constexpr int   kChunkHeight = 40;
constexpr int   kWaterLevel  = 10;
constexpr float kWaterY      = 10.85f;

enum BlockType : uint8_t {
    BLK_AIR          = 0,
    BLK_GRASS        = 1,
    BLK_DIRT         = 2,
    BLK_STONE        = 3,
    BLK_WOOD         = 4,
    BLK_LEAVES       = 5,
    BLK_SAND         = 6,
    BLK_SNOW         = 7,
    BLK_GOLD         = 8,
    BLK_TALLGRASS    = 9,
    BLK_FLOWER_WHITE = 10,
    BLK_FLOWER_RED   = 11,
    BLK_WATER        = 12
};

inline bool IsSolidBlock(uint8_t b) {
    return b != BLK_AIR && b != BLK_WATER && b != BLK_TALLGRASS && b != BLK_FLOWER_WHITE && b != BLK_FLOWER_RED;
}

inline bool IsOpaqueBlock(uint8_t b) {
    return IsSolidBlock(b) && b != BLK_LEAVES;
}

inline int FloorDiv(int a, int b) {
    int q = a / b;
    int r = a % b;
    if (r < 0) --q;
    return q;
}

inline int FloorMod(int a, int b) {
    int r = a % b;
    return (r < 0) ? (r + b) : r;
}

inline int64_t PackChunkKey(int cx, int cz) {
    return (static_cast<int64_t>(cx) << 32) | static_cast<uint32_t>(cz);
}

struct Chunk {
    int cx = 0, cz = 0;
    uint8_t blocks[kChunkSize][kChunkHeight][kChunkSize]{};
    ID3D11Buffer* solidVB = nullptr;
    ID3D11Buffer* solidIB = nullptr;
    UINT solidIndexCount  = 0;
    ID3D11Buffer* waterVB = nullptr;
    ID3D11Buffer* waterIB = nullptr;
    UINT waterIndexCount  = 0;
    bool dirty = true;

    ~Chunk() {
        ReleaseBuffers();
    }

    void ReleaseBuffers() {
        if (solidVB) { solidVB->Release(); solidVB = nullptr; }
        if (solidIB) { solidIB->Release(); solidIB = nullptr; }
        if (waterVB) { waterVB->Release(); waterVB = nullptr; }
        if (waterIB) { waterIB->Release(); waterIB = nullptr; }
        solidIndexCount = 0;
        waterIndexCount = 0;
    }
};

std::unordered_map<int64_t, std::unique_ptr<Chunk>> g_Chunks;
uint32_t g_WorldSeed = 202611u;

int ComputeTerrainHeight(int wx, int wz) {
    float fx = static_cast<float>(wx);
    float fz = static_cast<float>(wz);

    float cont = Fbm2D(fx * 0.014f, fz * 0.014f, g_WorldSeed, 4);
    float detail = Fbm2D(fx * 0.055f, fz * 0.055f, g_WorldSeed + 511u, 3);
    float mtnMask = std::max(0.0f, cont - 0.56f) * 2.8f;
    float mtn = mtnMask * mtnMask * 26.0f;

    float h = 5.0f + cont * 13.5f + (detail - 0.5f) * 4.5f + mtn;
    return std::clamp(static_cast<int>(roundf(h)), 3, kChunkHeight - 10);
}

bool HasTreeTrunkAt(int wx, int wz, int& outHeight, int& outType) {
    uint32_t h = Hash2D(wx, wz, g_WorldSeed + 9001u);
    if ((h % 47u) != 0u) return false;
    int ground = ComputeTerrainHeight(wx, wz);
    if (ground <= kWaterLevel + 1 || ground >= 24) return false;

    for (int dx = -2; dx <= 2; ++dx) {
        for (int dz = -2; dz <= 2; ++dz) {
            if (dx == 0 && dz == 0) continue;
            uint32_t nh = Hash2D(wx + dx, wz + dz, g_WorldSeed + 9001u);
            if ((nh % 47u) == 0u && nh > h) {
                return false;
            }
        }
    }

    float biome = Fbm2D(wx * 0.018f, wz * 0.018f, g_WorldSeed + 777u, 2);
    outType = (biome > 0.48f) ? 1 : 0; // 1 = pino alto, 0 = roble
    outHeight = (outType == 1) ? (7 + static_cast<int>((h >> 8) % 5u)) : (4 + static_cast<int>((h >> 8) % 3u));
    return true;
}

void GenerateChunkData(Chunk& ch) {
    memset(ch.blocks, BLK_AIR, sizeof(ch.blocks));
    int baseX = ch.cx * kChunkSize;
    int baseZ = ch.cz * kChunkSize;

    for (int lx = 0; lx < kChunkSize; ++lx) {
        for (int lz = 0; lz < kChunkSize; ++lz) {
            int wx = baseX + lx;
            int wz = baseZ + lz;
            int h = ComputeTerrainHeight(wx, wz);

            for (int y = 0; y <= h; ++y) {
                if (y == 0 || y < h - 3) {
                    ch.blocks[lx][y][lz] = BLK_STONE;
                } else if (y < h) {
                    ch.blocks[lx][y][lz] = (h <= kWaterLevel + 1) ? BLK_SAND : BLK_DIRT;
                } else {
                    if (h <= kWaterLevel + 1) ch.blocks[lx][y][lz] = BLK_SAND;
                    else if (h >= 24)         ch.blocks[lx][y][lz] = BLK_SNOW;
                    else                      ch.blocks[lx][y][lz] = BLK_GRASS;
                }
            }

            // Rellenar con agua hasta nivel del mar
            for (int y = h + 1; y <= kWaterLevel; ++y) {
                ch.blocks[lx][y][lz] = BLK_WATER;
            }

            // Pasto alto y flores sobre césped fuera del agua
            if (ch.blocks[lx][h][lz] == BLK_GRASS && h >= kWaterLevel + 1 && h + 1 < kChunkHeight) {
                uint32_t fh = Hash2D(wx, wz, g_WorldSeed + 3333u);
                if ((fh % 7u) == 0u)       ch.blocks[lx][h + 1][lz] = BLK_TALLGRASS;
                else if ((fh % 41u) == 0u) ch.blocks[lx][h + 1][lz] = BLK_FLOWER_WHITE;
                else if ((fh % 59u) == 0u) ch.blocks[lx][h + 1][lz] = BLK_FLOWER_RED;
            }
        }
    }

    // Estampar árboles deterministas sin cortes entre chunks
    for (int wx = baseX - 2; wx < baseX + kChunkSize + 2; ++wx) {
        for (int wz = baseZ - 2; wz < baseZ + kChunkSize + 2; ++wz) {
            int treeH = 0, treeType = 0;
            if (!HasTreeTrunkAt(wx, wz, treeH, treeType)) continue;
            int baseY = ComputeTerrainHeight(wx, wz);
            int topY = baseY + treeH;

            if (wx >= baseX && wx < baseX + kChunkSize && wz >= baseZ && wz < baseZ + kChunkSize) {
                int lx = wx - baseX, lz = wz - baseZ;
                for (int y = baseY + 1; y <= topY && y < kChunkHeight; ++y) {
                    ch.blocks[lx][y][lz] = BLK_WOOD;
                }
            }

            int dyMin = (treeType == 1) ? -4 : -2;
            int dyMax = 1;
            for (int dy = dyMin; dy <= dyMax; ++dy) {
                int rad = (treeType == 1) ? ((dy == 1) ? 0 : ((dy == 0 || dy == -2) ? 1 : 2)) : ((dy == 1) ? 1 : 2);
                int by = topY + dy;
                if (by < 1 || by >= kChunkHeight) continue;

                for (int ox = -rad; ox <= rad; ++ox) {
                    for (int oz = -rad; oz <= rad; ++oz) {
                        if (rad == 2 && abs(ox) == 2 && abs(oz) == 2) continue;
                        int bx = wx + ox, bz = wz + oz;
                        if (bx < baseX || bx >= baseX + kChunkSize || bz < baseZ || bz >= baseZ + kChunkSize) continue;
                        int lx = bx - baseX, lz = bz - baseZ;
                        if (ch.blocks[lx][by][lz] == BLK_AIR) {
                            ch.blocks[lx][by][lz] = BLK_LEAVES;
                        }
                    }
                }
            }
        }
    }
    ch.dirty = true;
}

uint8_t GetWorldBlock(int wx, int wy, int wz) {
    if (wy < 0) return BLK_STONE;
    if (wy >= kChunkHeight) return BLK_AIR;
    int cx = FloorDiv(wx, kChunkSize);
    int cz = FloorDiv(wz, kChunkSize);
    auto it = g_Chunks.find(PackChunkKey(cx, cz));
    if (it == g_Chunks.end()) return BLK_AIR;
    return it->second->blocks[FloorMod(wx, kChunkSize)][wy][FloorMod(wz, kChunkSize)];
}

void SetWorldBlock(int wx, int wy, int wz, uint8_t type) {
    if (wy < 1 || wy >= kChunkHeight) return;
    int cx = FloorDiv(wx, kChunkSize);
    int cz = FloorDiv(wz, kChunkSize);
    auto it = g_Chunks.find(PackChunkKey(cx, cz));
    if (it == g_Chunks.end()) return;

    int lx = FloorMod(wx, kChunkSize);
    int lz = FloorMod(wz, kChunkSize);
    it->second->blocks[lx][wy][lz] = type;
    it->second->dirty = true;

    auto markNeighbor = [&](int ncx, int ncz) {
        auto nit = g_Chunks.find(PackChunkKey(ncx, ncz));
        if (nit != g_Chunks.end()) nit->second->dirty = true;
    };
    if (lx == 0)              markNeighbor(cx - 1, cz);
    if (lx == kChunkSize - 1) markNeighbor(cx + 1, cz);
    if (lz == 0)              markNeighbor(cx, cz - 1);
    if (lz == kChunkSize - 1) markNeighbor(cx, cz + 1);
}

void GetBlockVisual(uint8_t blk, int faceDir, Vec3& outCol, float& outMat) {
    switch (blk) {
        case BLK_GRASS:
            if (faceDir == 2)      { outCol = {0.30f, 0.62f, 0.23f}; outMat = 0.0f; }
            else if (faceDir == 3) { outCol = {0.46f, 0.31f, 0.19f}; outMat = 2.0f; }
            else                   { outCol = {0.44f, 0.34f, 0.21f}; outMat = 1.0f; }
            break;
        case BLK_DIRT:   outCol = {0.46f, 0.31f, 0.19f}; outMat = 2.0f; break;
        case BLK_STONE:  outCol = {0.50f, 0.52f, 0.56f}; outMat = 3.0f; break;
        case BLK_WOOD:   outCol = {0.36f, 0.23f, 0.13f}; outMat = 4.0f; break;
        case BLK_LEAVES: outCol = {0.21f, 0.44f, 0.17f}; outMat = 5.0f; break;
        case BLK_SAND:   outCol = {0.82f, 0.76f, 0.56f}; outMat = 6.0f; break;
        case BLK_SNOW:   outCol = {0.92f, 0.95f, 0.99f}; outMat = 7.0f; break;
        case BLK_GOLD:   outCol = {0.96f, 0.78f, 0.22f}; outMat = 8.0f; break;
        default:         outCol = {1.0f, 1.0f, 1.0f};    outMat = 3.0f; break;
    }
}

float ComputeVertexAO(int wx, int wy, int wz, int face, int vIdx) {
    int occ = 0;
    if (face == 2) {
        static const int ox[4] = {-1, 1, 1, -1};
        static const int oz[4] = { 1, 1,-1, -1};
        bool s1 = IsOpaqueBlock(GetWorldBlock(wx + ox[vIdx], wy + 1, wz));
        bool s2 = IsOpaqueBlock(GetWorldBlock(wx, wy + 1, wz + oz[vIdx]));
        bool c  = IsOpaqueBlock(GetWorldBlock(wx + ox[vIdx], wy + 1, wz + oz[vIdx]));
        occ = (s1 && s2) ? 3 : (static_cast<int>(s1) + static_cast<int>(s2) + static_cast<int>(c));
    } else if (face != 3 && (vIdx == 0 || vIdx == 1)) {
        static const int dx[6] = {0, 0, 0, 0, 1, -1};
        static const int dz[6] = {1,-1, 0, 0, 0,  0};
        if (IsOpaqueBlock(GetWorldBlock(wx + dx[face], wy - 1, wz + dz[face]))) occ = 1;
    }
    static const float aoLut[4] = { 1.00f, 0.84f, 0.68f, 0.52f };
    return aoLut[occ];
}

void BuildChunkMesh(Chunk& ch) {
    ch.ReleaseBuffers();

    std::vector<VoxelVertex> sVerts, wVerts;
    std::vector<UINT> sIdx, wIdx;
    sVerts.reserve(4096);
    sIdx.reserve(6144);

    static const int dx[6] = { 0,  0,  0,  0,  1, -1};
    static const int dy[6] = { 0,  0,  1, -1,  0,  0};
    static const int dz[6] = { 1, -1,  0,  0,  0,  0};
    static const Vec3 normals[6] = { {0,0,1}, {0,0,-1}, {0,1,0}, {0,-1,0}, {1,0,0}, {-1,0,0} };
    static const Vec3 fv[6][4] = {
        { {0,0,1}, {1,0,1}, {1,1,1}, {0,1,1} }, // +Z
        { {1,0,0}, {0,0,0}, {0,1,0}, {1,1,0} }, // -Z
        { {0,1,1}, {1,1,1}, {1,1,0}, {0,1,0} }, // +Y
        { {0,0,0}, {1,0,0}, {1,0,1}, {0,0,1} }, // -Y
        { {1,0,1}, {1,0,0}, {1,1,0}, {1,1,1} }, // +X
        { {0,0,0}, {0,0,1}, {0,1,1}, {0,1,0} }  // -X
    };
    static const Vec2 fuv[4] = { {0,1}, {1,1}, {1,0}, {0,0} };

    int baseX = ch.cx * kChunkSize;
    int baseZ = ch.cz * kChunkSize;

    for (int lx = 0; lx < kChunkSize; ++lx) {
        for (int lz = 0; lz < kChunkSize; ++lz) {
            int wx = baseX + lx;
            int wz = baseZ + lz;

            for (int y = 0; y < kChunkHeight; ++y) {
                uint8_t blk = ch.blocks[lx][y][lz];
                if (blk == BLK_AIR) continue;

                // Bloques de agua -> malla waterVB / waterIB
                if (blk == BLK_WATER) {
                    float topY = (y == kWaterLevel) ? kWaterY : static_cast<float>(y + 1);
                    if (GetWorldBlock(wx, y + 1, wz) != BLK_WATER) {
                        UINT wb = static_cast<UINT>(wVerts.size());
                        wVerts.push_back({ {(float)wx,     topY, (float)wz + 1}, {0,1,0}, {1,1,1,1}, {0,1}, 0 });
                        wVerts.push_back({ {(float)wx + 1, topY, (float)wz + 1}, {0,1,0}, {1,1,1,1}, {1,1}, 0 });
                        wVerts.push_back({ {(float)wx + 1, topY, (float)wz},     {0,1,0}, {1,1,1,1}, {1,0}, 0 });
                        wVerts.push_back({ {(float)wx,     topY, (float)wz},     {0,1,0}, {1,1,1,1}, {0,0}, 0 });
                        wIdx.push_back(wb + 0); wIdx.push_back(wb + 1); wIdx.push_back(wb + 2);
                        wIdx.push_back(wb + 0); wIdx.push_back(wb + 2); wIdx.push_back(wb + 3);
                    }
                    // Caras laterales visibles hacia el aire (por ejemplo, agua colocada en altura)
                    for (int f = 0; f < 6; ++f) {
                        if (f == 2 || f == 3) continue;
                        if (GetWorldBlock(wx + dx[f], y + dy[f], wz + dz[f]) == BLK_AIR) {
                            UINT wb = static_cast<UINT>(wVerts.size());
                            for (int v = 0; v < 4; ++v) {
                                float vy = (fv[f][v].y > 0.5f) ? topY : static_cast<float>(y);
                                wVerts.push_back({ {wx + fv[f][v].x, vy, wz + fv[f][v].z}, normals[f], {1,1,1,1}, fuv[v], 0 });
                            }
                            wIdx.push_back(wb + 0); wIdx.push_back(wb + 1); wIdx.push_back(wb + 2);
                            wIdx.push_back(wb + 0); wIdx.push_back(wb + 2); wIdx.push_back(wb + 3);
                        }
                    }
                    continue;
                }

                // Vegetación cruzada (pasto alto y flores)
                if (blk == BLK_TALLGRASS || blk == BLK_FLOWER_WHITE || blk == BLK_FLOWER_RED) {
                    float mat = (blk == BLK_TALLGRASS) ? 9.0f : ((blk == BLK_FLOWER_WHITE) ? 10.0f : 11.0f);
                    auto addCrossPlane = [&](Vec3 a, Vec3 b) {
                        UINT bv = static_cast<UINT>(sVerts.size());
                        sVerts.push_back({ {wx + a.x, (float)y,     wz + a.z}, {0,1,0}, {1,1,1,0.95f}, {0,1}, mat });
                        sVerts.push_back({ {wx + b.x, (float)y,     wz + b.z}, {0,1,0}, {1,1,1,0.95f}, {1,1}, mat });
                        sVerts.push_back({ {wx + b.x, (float)y + 1, wz + b.z}, {0,1,0}, {1,1,1,1.00f}, {1,0}, mat });
                        sVerts.push_back({ {wx + a.x, (float)y + 1, wz + a.z}, {0,1,0}, {1,1,1,1.00f}, {0,0}, mat });
                        sIdx.push_back(bv+0); sIdx.push_back(bv+1); sIdx.push_back(bv+2);
                        sIdx.push_back(bv+0); sIdx.push_back(bv+2); sIdx.push_back(bv+3);
                        sIdx.push_back(bv+0); sIdx.push_back(bv+2); sIdx.push_back(bv+1);
                        sIdx.push_back(bv+0); sIdx.push_back(bv+3); sIdx.push_back(bv+2);
                    };
                    addCrossPlane({0.15f, 0, 0.15f}, {0.85f, 0, 0.85f});
                    addCrossPlane({0.85f, 0, 0.15f}, {0.15f, 0, 0.85f});
                    continue;
                }

                // Bloques sólidos con face culling + AO
                for (int f = 0; f < 6; ++f) {
                    uint8_t nb = GetWorldBlock(wx + dx[f], y + dy[f], wz + dz[f]);
                    if (IsOpaqueBlock(nb)) continue;
                    if (blk == BLK_LEAVES && nb == BLK_LEAVES && (f == 1 || f == 3 || f == 5)) continue;

                    Vec3 col; float mat;
                    GetBlockVisual(blk, f, col, mat);

                    UINT bv = static_cast<UINT>(sVerts.size());
                    for (int v = 0; v < 4; ++v) {
                        float ao = ComputeVertexAO(wx, y, wz, f, v);
                        sVerts.push_back({
                            { wx + fv[f][v].x, y + fv[f][v].y, wz + fv[f][v].z },
                            normals[f],
                            { col.x, col.y, col.z, ao },
                            fuv[v],
                            mat
                        });
                    }
                    sIdx.push_back(bv+0); sIdx.push_back(bv+1); sIdx.push_back(bv+2);
                    sIdx.push_back(bv+0); sIdx.push_back(bv+2); sIdx.push_back(bv+3);
                }
            }
        }
    }

    if (!sIdx.empty()) {
        ch.solidIndexCount = static_cast<UINT>(sIdx.size());
        D3D11_BUFFER_DESC vbd{};
        vbd.ByteWidth = static_cast<UINT>(sVerts.size() * sizeof(VoxelVertex));
        vbd.Usage     = D3D11_USAGE_DEFAULT;
        vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA vsd{};
        vsd.pSysMem = sVerts.data();
        g_pd3dDevice->CreateBuffer(&vbd, &vsd, &ch.solidVB);

        D3D11_BUFFER_DESC ibd{};
        ibd.ByteWidth = static_cast<UINT>(sIdx.size() * sizeof(UINT));
        ibd.Usage     = D3D11_USAGE_DEFAULT;
        ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA isd{};
        isd.pSysMem = sIdx.data();
        g_pd3dDevice->CreateBuffer(&ibd, &isd, &ch.solidIB);
    }

    if (!wIdx.empty()) {
        ch.waterIndexCount = static_cast<UINT>(wIdx.size());
        D3D11_BUFFER_DESC vbd{};
        vbd.ByteWidth = static_cast<UINT>(wVerts.size() * sizeof(VoxelVertex));
        vbd.Usage     = D3D11_USAGE_DEFAULT;
        vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA vsd{};
        vsd.pSysMem = wVerts.data();
        g_pd3dDevice->CreateBuffer(&vbd, &vsd, &ch.waterVB);

        D3D11_BUFFER_DESC ibd{};
        ibd.ByteWidth = static_cast<UINT>(wIdx.size() * sizeof(UINT));
        ibd.Usage     = D3D11_USAGE_DEFAULT;
        ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA isd{};
        isd.pSysMem = wIdx.data();
        g_pd3dDevice->CreateBuffer(&ibd, &isd, &ch.waterIB);
    }

    ch.dirty = false;
}

void UpdateChunksAroundPlayer(const Vec3& playerPos, int renderDist, bool immediate) {
    int pcx = FloorDiv(static_cast<int>(floorf(playerPos.x)), kChunkSize);
    int pcz = FloorDiv(static_cast<int>(floorf(playerPos.z)), kChunkSize);

    for (auto it = g_Chunks.begin(); it != g_Chunks.end(); ) {
        if (abs(it->second->cx - pcx) > renderDist + 1 || abs(it->second->cz - pcz) > renderDist + 1) {
            it = g_Chunks.erase(it);
        } else {
            ++it;
        }
    }

    int genBudget = immediate ? 49 : 2;
    for (int r = 0; r <= renderDist && genBudget > 0; ++r) {
        for (int dx = -r; dx <= r && genBudget > 0; ++dx) {
            for (int dz = -r; dz <= r && genBudget > 0; ++dz) {
                if (abs(dx) != r && abs(dz) != r) continue;
                int cx = pcx + dx, cz = pcz + dz;
                int64_t key = PackChunkKey(cx, cz);
                if (g_Chunks.find(key) == g_Chunks.end()) {
                    auto ch = std::make_unique<Chunk>();
                    ch->cx = cx;
                    ch->cz = cz;
                    GenerateChunkData(*ch);
                    g_Chunks[key] = std::move(ch);
                    for (int n = 0; n < 4; ++n) {
                        static const int ndx[4] = {1,-1,0,0};
                        static const int ndz[4] = {0,0,1,-1};
                        auto nit = g_Chunks.find(PackChunkKey(cx + ndx[n], cz + ndz[n]));
                        if (nit != g_Chunks.end()) nit->second->dirty = true;
                    }
                    --genBudget;
                }
            }
        }
    }

    int meshBudget = immediate ? 49 : 3;
    for (int r = 0; r <= renderDist && meshBudget > 0; ++r) {
        for (int dx = -r; dx <= r && meshBudget > 0; ++dx) {
            for (int dz = -r; dz <= r && meshBudget > 0; ++dz) {
                if (abs(dx) != r && abs(dz) != r) continue;
                auto it = g_Chunks.find(PackChunkKey(pcx + dx, pcz + dz));
                if (it != g_Chunks.end() && it->second->dirty) {
                    BuildChunkMesh(*it->second);
                    --meshBudget;
                }
            }
        }
    }
}

// ============================================================
// Animales 3D Voxel (Ovejas, Vacas, Cerdos, Gallinas)
// ============================================================
enum AnimalType { ANIMAL_SHEEP = 0, ANIMAL_COW = 1, ANIMAL_PIG = 2, ANIMAL_CHICKEN = 3 };

struct Animal {
    AnimalType type = ANIMAL_SHEEP;
    Vec3  pos;
    float yaw        = 0.0f;
    float targetYaw  = 0.0f;
    float velY       = 0.0f;
    float walkPhase  = 0.0f;
    float stateTimer = 0.0f;
    bool  walking    = true;
};

std::vector<Animal> g_Animals;
std::mt19937 g_Rng(1337u);

float RandRange(float a, float b) {
    return std::uniform_real_distribution<float>(a, b)(g_Rng);
}

int GetSurfaceHeightLoaded(int wx, int wz) {
    for (int y = kChunkHeight - 2; y >= 1; --y) {
        uint8_t b = GetWorldBlock(wx, y, wz);
        if (IsSolidBlock(b) || b == BLK_WATER) return y;
    }
    return -1;
}

void UpdateAnimals(const Vec3& playerPos, float dt) {
    for (int i = static_cast<int>(g_Animals.size()) - 1; i >= 0; --i) {
        Vec3 d = g_Animals[i].pos - playerPos;
        if (d.x * d.x + d.z * d.z > 68.0f * 68.0f || g_Animals[i].pos.y < 0.0f) {
            g_Animals.erase(g_Animals.begin() + i);
        }
    }

    if (g_Animals.size() < 20) {
        float ang = RandRange(0.0f, 6.28318f);
        float dist = RandRange(10.0f, 44.0f);
        int sx = static_cast<int>(floorf(playerPos.x + cosf(ang) * dist));
        int sz = static_cast<int>(floorf(playerPos.z + sinf(ang) * dist));
        int sy = GetSurfaceHeightLoaded(sx, sz);
        if (sy > kWaterLevel && GetWorldBlock(sx, sy, sz) == BLK_GRASS) {
            Animal a;
            a.type = static_cast<AnimalType>(g_Rng() % 4);
            a.pos  = {sx + 0.5f, sy + 1.02f, sz + 0.5f};
            a.yaw  = RandRange(0.0f, 6.28318f);
            a.targetYaw = a.yaw;
            a.stateTimer = RandRange(1.5f, 4.5f);
            a.walking = true;
            g_Animals.push_back(a);
        }
    }

    for (auto& a : g_Animals) {
        a.stateTimer -= dt;
        if (a.stateTimer <= 0.0f) {
            a.walking = (g_Rng() % 3) != 0;
            a.targetYaw = a.yaw + RandRange(-1.8f, 1.8f);
            a.stateTimer = RandRange(1.8f, 5.0f);
        }

        float dyaw = a.targetYaw - a.yaw;
        a.yaw += dyaw * std::clamp(dt * 3.5f, 0.0f, 1.0f);

        if (a.walking) {
            float speed = (a.type == ANIMAL_CHICKEN) ? 1.8f : 1.35f;
            float nx = a.pos.x + sinf(a.yaw) * speed * dt;
            float nz = a.pos.z + cosf(a.yaw) * speed * dt;
            int gx = static_cast<int>(floorf(nx));
            int gz = static_cast<int>(floorf(nz));
            int gy = static_cast<int>(floorf(a.pos.y));

            int surf = GetSurfaceHeightLoaded(gx, gz);
            if (surf < 0 || GetWorldBlock(gx, surf, gz) == BLK_WATER || surf <= kWaterLevel) {
                a.targetYaw += 2.2f;
            } else if (!IsSolidBlock(GetWorldBlock(gx, gy, gz)) && !IsSolidBlock(GetWorldBlock(gx, gy + 1, gz))) {
                a.pos.x = nx;
                a.pos.z = nz;
            } else if (!IsSolidBlock(GetWorldBlock(gx, gy + 1, gz)) && !IsSolidBlock(GetWorldBlock(gx, gy + 2, gz))) {
                a.velY = 5.4f;
                a.pos.x = nx;
                a.pos.z = nz;
            } else {
                a.targetYaw += 1.9f;
            }
            a.walkPhase += dt * (speed * 4.5f);
        }

        a.velY -= 18.0f * dt;
        float nextY = a.pos.y + a.velY * dt;
        int bx = static_cast<int>(floorf(a.pos.x));
        int bz = static_cast<int>(floorf(a.pos.z));
        int by = static_cast<int>(floorf(nextY - 0.05f));
        if (IsSolidBlock(GetWorldBlock(bx, by, bz)) && a.velY <= 0.0f) {
            a.pos.y = static_cast<float>(by + 1);
            a.velY = 0.0f;
        } else {
            a.pos.y = nextY;
        }
    }
}

void AppendAnimalBox(
    std::vector<VoxelVertex>& verts,
    std::vector<UINT>& indices,
    const Vec3& pivot,
    float yaw,
    float pitchX,
    const Vec3& localOffset,
    const Vec3& halfSize,
    const Vec3& col
) {
    float cy = cosf(yaw), sy = sinf(yaw);
    float cp = cosf(pitchX), sp = sinf(pitchX);

    auto xform = [&](const Vec3& p) -> Vec3 {
        Vec3 r1(p.x, p.y * cp - p.z * sp, p.y * sp + p.z * cp);
        Vec3 l = r1 + localOffset;
        return { pivot.x + l.x * cy + l.z * sy, pivot.y + l.y, pivot.z - l.x * sy + l.z * cy };
    };

    auto xnorm = [&](const Vec3& n) -> Vec3 {
        Vec3 r1(n.x, n.y * cp - n.z * sp, n.y * sp + n.z * cp);
        return Normalize({ r1.x * cy + r1.z * sy, r1.y, -r1.x * sy + r1.z * cy });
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

    for (int f = 0; f < 6; ++f) {
        UINT bv = static_cast<UINT>(verts.size());
        Vec3 n = xnorm(normals[f]);
        for (int v = 0; v < 4; ++v) {
            Vec3 lp(fv[f][v].x * halfSize.x, fv[f][v].y * halfSize.y, fv[f][v].z * halfSize.z);
            verts.push_back({ xform(lp), n, {col.x, col.y, col.z, 1.0f}, {0.5f, 0.5f}, 12.0f });
        }
        indices.push_back(bv+0); indices.push_back(bv+1); indices.push_back(bv+2);
        indices.push_back(bv+0); indices.push_back(bv+2); indices.push_back(bv+3);
    }
}

UINT UploadAnimalsMesh() {
    static std::vector<VoxelVertex> verts;
    static std::vector<UINT> indices;
    verts.clear();
    indices.clear();

    for (const auto& a : g_Animals) {
        float legSwing = a.walking ? sinf(a.walkPhase) * 0.45f : 0.0f;

        if (a.type == ANIMAL_SHEEP) {
            Vec3 wool{0.94f, 0.94f, 0.92f}, skin{0.82f, 0.70f, 0.60f};
            AppendAnimalBox(verts, indices, a.pos, a.yaw, 0.0f, {0.0f, 0.68f, 0.0f},  {0.34f, 0.30f, 0.52f}, wool);
            AppendAnimalBox(verts, indices, a.pos, a.yaw, 0.0f, {0.0f, 0.85f, 0.58f}, {0.22f, 0.22f, 0.24f}, skin);
            AppendAnimalBox(verts, indices, a.pos, a.yaw,  legSwing, {-0.18f, 0.22f,  0.32f}, {0.09f, 0.22f, 0.09f}, skin);
            AppendAnimalBox(verts, indices, a.pos, a.yaw, -legSwing, { 0.18f, 0.22f,  0.32f}, {0.09f, 0.22f, 0.09f}, skin);
            AppendAnimalBox(verts, indices, a.pos, a.yaw, -legSwing, {-0.18f, 0.22f, -0.32f}, {0.09f, 0.22f, 0.09f}, skin);
            AppendAnimalBox(verts, indices, a.pos, a.yaw,  legSwing, { 0.18f, 0.22f, -0.32f}, {0.09f, 0.22f, 0.09f}, skin);
        } else if (a.type == ANIMAL_COW) {
            Vec3 brown{0.34f, 0.22f, 0.14f}, spot{0.90f, 0.88f, 0.84f}, dark{0.20f, 0.14f, 0.10f};
            AppendAnimalBox(verts, indices, a.pos, a.yaw, 0.0f, {0.0f, 0.78f, 0.0f},  {0.36f, 0.34f, 0.58f}, brown);
            AppendAnimalBox(verts, indices, a.pos, a.yaw, 0.0f, {0.10f, 0.88f, 0.05f},{0.28f, 0.26f, 0.22f}, spot);
            AppendAnimalBox(verts, indices, a.pos, a.yaw, 0.0f, {0.0f, 0.96f, 0.66f}, {0.24f, 0.24f, 0.22f}, dark);
            AppendAnimalBox(verts, indices, a.pos, a.yaw,  legSwing, {-0.20f, 0.24f,  0.36f}, {0.10f, 0.24f, 0.10f}, dark);
            AppendAnimalBox(verts, indices, a.pos, a.yaw, -legSwing, { 0.20f, 0.24f,  0.36f}, {0.10f, 0.24f, 0.10f}, dark);
            AppendAnimalBox(verts, indices, a.pos, a.yaw, -legSwing, {-0.20f, 0.24f, -0.36f}, {0.10f, 0.24f, 0.10f}, dark);
            AppendAnimalBox(verts, indices, a.pos, a.yaw,  legSwing, { 0.20f, 0.24f, -0.36f}, {0.10f, 0.24f, 0.10f}, dark);
        } else if (a.type == ANIMAL_PIG) {
            Vec3 pink{0.95f, 0.62f, 0.66f}, snout{0.86f, 0.48f, 0.54f};
            AppendAnimalBox(verts, indices, a.pos, a.yaw, 0.0f, {0.0f, 0.50f, 0.0f},  {0.30f, 0.24f, 0.46f}, pink);
            AppendAnimalBox(verts, indices, a.pos, a.yaw, 0.0f, {0.0f, 0.58f, 0.50f}, {0.22f, 0.20f, 0.20f}, pink);
            AppendAnimalBox(verts, indices, a.pos, a.yaw, 0.0f, {0.0f, 0.54f, 0.72f}, {0.12f, 0.08f, 0.06f}, snout);
            AppendAnimalBox(verts, indices, a.pos, a.yaw,  legSwing, {-0.16f, 0.16f,  0.26f}, {0.08f, 0.16f, 0.08f}, pink);
            AppendAnimalBox(verts, indices, a.pos, a.yaw, -legSwing, { 0.16f, 0.16f,  0.26f}, {0.08f, 0.16f, 0.08f}, pink);
            AppendAnimalBox(verts, indices, a.pos, a.yaw, -legSwing, {-0.16f, 0.16f, -0.26f}, {0.08f, 0.16f, 0.08f}, pink);
            AppendAnimalBox(verts, indices, a.pos, a.yaw,  legSwing, { 0.16f, 0.16f, -0.26f}, {0.08f, 0.16f, 0.08f}, pink);
        } else {
            Vec3 white{0.96f, 0.96f, 0.96f}, beak{0.96f, 0.78f, 0.18f}, red{0.90f, 0.18f, 0.18f};
            AppendAnimalBox(verts, indices, a.pos, a.yaw, 0.0f, {0.0f, 0.36f, 0.0f},  {0.18f, 0.18f, 0.24f}, white);
            AppendAnimalBox(verts, indices, a.pos, a.yaw, 0.0f, {0.0f, 0.56f, 0.22f}, {0.12f, 0.14f, 0.12f}, white);
            AppendAnimalBox(verts, indices, a.pos, a.yaw, 0.0f, {0.0f, 0.54f, 0.36f}, {0.06f, 0.04f, 0.07f}, beak);
            AppendAnimalBox(verts, indices, a.pos, a.yaw, 0.0f, {0.0f, 0.46f, 0.34f}, {0.04f, 0.05f, 0.04f}, red);
            AppendAnimalBox(verts, indices, a.pos, a.yaw,  legSwing, {-0.08f, 0.10f, 0.0f}, {0.03f, 0.10f, 0.03f}, beak);
            AppendAnimalBox(verts, indices, a.pos, a.yaw, -legSwing, { 0.08f, 0.10f, 0.0f}, {0.03f, 0.10f, 0.03f}, beak);
        }
    }

    if (verts.empty() || verts.size() > g_animalMaxVerts || indices.size() > g_animalMaxIndices) return 0;

    D3D11_MAPPED_SUBRESOURCE mv{}, mi{};
    if (SUCCEEDED(g_pd3dDeviceContext->Map(g_animalVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mv))) {
        memcpy(mv.pData, verts.data(), verts.size() * sizeof(VoxelVertex));
        g_pd3dDeviceContext->Unmap(g_animalVB, 0);
    }
    if (SUCCEEDED(g_pd3dDeviceContext->Map(g_animalIB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mi))) {
        memcpy(mi.pData, indices.data(), indices.size() * sizeof(UINT));
        g_pd3dDeviceContext->Unmap(g_animalIB, 0);
    }
    return static_cast<UINT>(indices.size());
}

// ============================================================
// Raycast & Colisiones
// ============================================================
struct RaycastHit {
    bool hit = false;
    int bx = 0, by = 0, bz = 0;
    int nx = 0, ny = 0, nz = 0;
};

RaycastHit RaycastVoxels(const Vec3& origin, const Vec3& dir, float maxDist) {
    RaycastHit res;
    int x = static_cast<int>(floorf(origin.x));
    int y = static_cast<int>(floorf(origin.y));
    int z = static_cast<int>(floorf(origin.z));

    int stepX = (dir.x > 0) ? 1 : -1;
    int stepY = (dir.y > 0) ? 1 : -1;
    int stepZ = (dir.z > 0) ? 1 : -1;

    float tDeltaX = (fabsf(dir.x) > 1e-6f) ? fabsf(1.0f / dir.x) : 1e9f;
    float tDeltaY = (fabsf(dir.y) > 1e-6f) ? fabsf(1.0f / dir.y) : 1e9f;
    float tDeltaZ = (fabsf(dir.z) > 1e-6f) ? fabsf(1.0f / dir.z) : 1e9f;

    float tMaxX = (dir.x > 0) ? ((x + 1.0f - origin.x) * tDeltaX) : ((origin.x - x) * tDeltaX);
    float tMaxY = (dir.y > 0) ? ((y + 1.0f - origin.y) * tDeltaY) : ((origin.y - y) * tDeltaY);
    float tMaxZ = (dir.z > 0) ? ((z + 1.0f - origin.z) * tDeltaZ) : ((origin.z - z) * tDeltaZ);

    float dist = 0.0f;
    int lastNx = 0, lastNy = 0, lastNz = 0;

    while (dist <= maxDist) {
        if (IsSolidBlock(GetWorldBlock(x, y, z))) {
            res.hit = true;
            res.bx = x; res.by = y; res.bz = z;
            res.nx = lastNx; res.ny = lastNy; res.nz = lastNz;
            return res;
        }
        if (tMaxX < tMaxY && tMaxX < tMaxZ) {
            dist = tMaxX; tMaxX += tDeltaX; x += stepX;
            lastNx = -stepX; lastNy = 0; lastNz = 0;
        } else if (tMaxY < tMaxZ) {
            dist = tMaxY; tMaxY += tDeltaY; y += stepY;
            lastNx = 0; lastNy = -stepY; lastNz = 0;
        } else {
            dist = tMaxZ; tMaxZ += tDeltaZ; z += stepZ;
            lastNx = 0; lastNy = 0; lastNz = -stepZ;
        }
    }
    return res;
}

bool PlayerIntersectsSolid(const Vec3& feetPos) {
    const float r = 0.28f;
    const float h = 1.65f;
    int minX = static_cast<int>(floorf(feetPos.x - r));
    int maxX = static_cast<int>(floorf(feetPos.x + r));
    int minY = static_cast<int>(floorf(feetPos.y));
    int maxY = static_cast<int>(floorf(feetPos.y + h));
    int minZ = static_cast<int>(floorf(feetPos.z - r));
    int maxZ = static_cast<int>(floorf(feetPos.z + r));

    for (int x = minX; x <= maxX; ++x)
        for (int y = minY; y <= maxY; ++y)
            for (int z = minZ; z <= maxZ; ++z)
                if (IsSolidBlock(GetWorldBlock(x, y, z))) return true;
    return false;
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

    D3D11_TEXTURE2D_DESC hdrDesc{};
    hdrDesc.Width            = width;
    hdrDesc.Height           = height;
    hdrDesc.MipLevels        = 1;
    hdrDesc.ArraySize        = 1;
    hdrDesc.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
    hdrDesc.SampleDesc.Count = 1;
    hdrDesc.Usage            = D3D11_USAGE_DEFAULT;
    hdrDesc.BindFlags        = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (SUCCEEDED(g_pd3dDevice->CreateTexture2D(&hdrDesc, nullptr, &g_sceneTex)) && g_sceneTex) {
        g_pd3dDevice->CreateRenderTargetView(g_sceneTex, nullptr, &g_sceneRTV);
        g_pd3dDevice->CreateShaderResourceView(g_sceneTex, nullptr, &g_sceneSRV);
    }

    D3D11_TEXTURE2D_DESC depthDesc{};
    depthDesc.Width            = width;
    depthDesc.Height           = height;
    depthDesc.MipLevels        = 1;
    depthDesc.ArraySize        = 1;
    depthDesc.Format           = DXGI_FORMAT_D24_UNORM_S8_UINT;
    depthDesc.SampleDesc.Count = 1;
    depthDesc.Usage            = D3D11_USAGE_DEFAULT;
    depthDesc.BindFlags        = D3D11_BIND_DEPTH_STENCIL;
    if (SUCCEEDED(g_pd3dDevice->CreateTexture2D(&depthDesc, nullptr, &g_depthStencilBuffer)) && g_depthStencilBuffer) {
        g_pd3dDevice->CreateDepthStencilView(g_depthStencilBuffer, nullptr, &g_depthStencilView);
    }

    UINT rw = std::max<UINT>(1, width / 2);
    UINT rh = std::max<UINT>(1, height / 2);
    D3D11_TEXTURE2D_DESC rDesc{};
    rDesc.Width            = rw;
    rDesc.Height           = rh;
    rDesc.MipLevels        = 1;
    rDesc.ArraySize        = 1;
    rDesc.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
    rDesc.SampleDesc.Count = 1;
    rDesc.Usage            = D3D11_USAGE_DEFAULT;
    rDesc.BindFlags        = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (SUCCEEDED(g_pd3dDevice->CreateTexture2D(&rDesc, nullptr, &g_reflectTex)) && g_reflectTex) {
        g_pd3dDevice->CreateRenderTargetView(g_reflectTex, nullptr, &g_reflectRTV);
        g_pd3dDevice->CreateShaderResourceView(g_reflectTex, nullptr, &g_reflectSRV);
    }

    D3D11_TEXTURE2D_DESC rdDesc{};
    rdDesc.Width            = rw;
    rdDesc.Height           = rh;
    rdDesc.MipLevels        = 1;
    rdDesc.ArraySize        = 1;
    rdDesc.Format           = DXGI_FORMAT_D24_UNORM_S8_UINT;
    rdDesc.SampleDesc.Count = 1;
    rdDesc.Usage            = D3D11_USAGE_DEFAULT;
    rdDesc.BindFlags        = D3D11_BIND_DEPTH_STENCIL;
    if (SUCCEEDED(g_pd3dDevice->CreateTexture2D(&rdDesc, nullptr, &g_reflectDepthBuf)) && g_reflectDepthBuf) {
        g_pd3dDevice->CreateDepthStencilView(g_reflectDepthBuf, nullptr, &g_reflectDepthDSV);
    }
}

void CleanupRenderTargets() {
    if (g_reflectDepthDSV)      { g_reflectDepthDSV->Release();      g_reflectDepthDSV = nullptr; }
    if (g_reflectDepthBuf)      { g_reflectDepthBuf->Release();      g_reflectDepthBuf = nullptr; }
    if (g_reflectSRV)           { g_reflectSRV->Release();           g_reflectSRV = nullptr; }
    if (g_reflectRTV)           { g_reflectRTV->Release();           g_reflectRTV = nullptr; }
    if (g_reflectTex)           { g_reflectTex->Release();           g_reflectTex = nullptr; }
    if (g_depthStencilView)     { g_depthStencilView->Release();     g_depthStencilView = nullptr; }
    if (g_depthStencilBuffer)   { g_depthStencilBuffer->Release();   g_depthStencilBuffer = nullptr; }
    if (g_sceneSRV)             { g_sceneSRV->Release();             g_sceneSRV = nullptr; }
    if (g_sceneRTV)             { g_sceneRTV->Release();             g_sceneRTV = nullptr; }
    if (g_sceneTex)             { g_sceneTex->Release();             g_sceneTex = nullptr; }
    if (g_mainRenderTargetView) { g_mainRenderTargetView->Release(); g_mainRenderTargetView = nullptr; }
}

bool CompileShader(const char* src, const char* entry, const char* target, ID3DBlob** outBlob) {
    ID3DBlob* err = nullptr;
    HRESULT hr = D3DCompile(src, strlen(src), nullptr, nullptr, nullptr, entry, target, 0, 0, outBlob, &err);
    if (FAILED(hr)) {
        const char* msg = err ? static_cast<const char*>(err->GetBufferPointer()) : "Error desconocido compilando shader HLSL.";
        MessageBoxA(nullptr, msg, entry, MB_ICONERROR | MB_OK);
        if (err) err->Release();
        return false;
    }
    if (err) err->Release();
    return true;
}

bool InitPipeline() {
    ID3DBlob *vsV = nullptr, *psV = nullptr, *psW = nullptr;
    ID3DBlob *vsS = nullptr, *psSky = nullptr, *psPost = nullptr;

    if (!CompileShader(kVoxelShaders, "VS", "vs_4_0", &vsV)) return false;
    if (!CompileShader(kVoxelShaders, "PS_Voxel", "ps_4_0", &psV)) { vsV->Release(); return false; }
    if (!CompileShader(kVoxelShaders, "PS_Water", "ps_4_0", &psW)) { vsV->Release(); psV->Release(); return false; }
    if (!CompileShader(kPostShaders, "VS_Screen", "vs_4_0", &vsS)) { vsV->Release(); psV->Release(); psW->Release(); return false; }
    if (!CompileShader(kPostShaders, "PS_Sky", "ps_4_0", &psSky)) { vsV->Release(); psV->Release(); psW->Release(); vsS->Release(); return false; }
    if (!CompileShader(kPostShaders, "PS_Post", "ps_4_0", &psPost)) { vsV->Release(); psV->Release(); psW->Release(); vsS->Release(); psSky->Release(); return false; }

    g_pd3dDevice->CreateVertexShader(vsV->GetBufferPointer(), vsV->GetBufferSize(), nullptr, &g_vsVoxel);
    g_pd3dDevice->CreatePixelShader(psV->GetBufferPointer(), psV->GetBufferSize(), nullptr, &g_psVoxel);
    g_pd3dDevice->CreatePixelShader(psW->GetBufferPointer(), psW->GetBufferSize(), nullptr, &g_psWater);
    g_pd3dDevice->CreateVertexShader(vsS->GetBufferPointer(), vsS->GetBufferSize(), nullptr, &g_vsScreen);
    g_pd3dDevice->CreatePixelShader(psSky->GetBufferPointer(), psSky->GetBufferSize(), nullptr, &g_psSky);
    g_pd3dDevice->CreatePixelShader(psPost->GetBufferPointer(), psPost->GetBufferSize(), nullptr, &g_psPost);

    D3D11_INPUT_ELEMENT_DESC layout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT,          0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    g_pd3dDevice->CreateInputLayout(layout, 5, vsV->GetBufferPointer(), vsV->GetBufferSize(), &g_inputLayout);

    vsV->Release(); psV->Release(); psW->Release(); vsS->Release(); psSky->Release(); psPost->Release();

    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth      = sizeof(VoxelCB);
    cbd.Usage          = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    g_pd3dDevice->CreateBuffer(&cbd, nullptr, &g_voxelCB);

    D3D11_BUFFER_DESC pbd{};
    pbd.ByteWidth      = sizeof(PostCB);
    pbd.Usage          = D3D11_USAGE_DYNAMIC;
    pbd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    pbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    g_pd3dDevice->CreateBuffer(&pbd, nullptr, &g_postCB);

    D3D11_BUFFER_DESC avbd{};
    avbd.ByteWidth      = g_animalMaxVerts * static_cast<UINT>(sizeof(VoxelVertex));
    avbd.Usage          = D3D11_USAGE_DYNAMIC;
    avbd.BindFlags      = D3D11_BIND_VERTEX_BUFFER;
    avbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    g_pd3dDevice->CreateBuffer(&avbd, nullptr, &g_animalVB);

    D3D11_BUFFER_DESC aibd{};
    aibd.ByteWidth      = g_animalMaxIndices * static_cast<UINT>(sizeof(UINT));
    aibd.Usage          = D3D11_USAGE_DYNAMIC;
    aibd.BindFlags      = D3D11_BIND_INDEX_BUFFER;
    aibd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    g_pd3dDevice->CreateBuffer(&aibd, nullptr, &g_animalIB);

    const VoxelVertex cubeV[] = {
        {{0,0,1},{0,0,1},{0.1f,0.1f,0.1f,1},{0,0},12}, {{1,0,1},{0,0,1},{0.1f,0.1f,0.1f,1},{0,0},12},
        {{1,1,1},{0,0,1},{0.1f,0.1f,0.1f,1},{0,0},12}, {{0,1,1},{0,0,1},{0.1f,0.1f,0.1f,1},{0,0},12},
        {{1,0,0},{0,0,-1},{0.1f,0.1f,0.1f,1},{0,0},12}, {{0,0,0},{0,0,-1},{0.1f,0.1f,0.1f,1},{0,0},12},
        {{0,1,0},{0,0,-1},{0.1f,0.1f,0.1f,1},{0,0},12}, {{1,1,0},{0,0,-1},{0.1f,0.1f,0.1f,1},{0,0},12},
    };
    const UINT cubeI[] = { 0,1, 1,2, 2,3, 3,0, 4,5, 5,6, 6,7, 7,4, 0,5, 1,4, 2,7, 3,6 };
    D3D11_BUFFER_DESC cvbd{};
    cvbd.ByteWidth = sizeof(cubeV);
    cvbd.Usage     = D3D11_USAGE_DEFAULT;
    cvbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA cvsd{};
    cvsd.pSysMem = cubeV;
    g_pd3dDevice->CreateBuffer(&cvbd, &cvsd, &g_unitCubeVB);

    D3D11_BUFFER_DESC cibd{};
    cibd.ByteWidth = sizeof(cubeI);
    cibd.Usage     = D3D11_USAGE_DEFAULT;
    cibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA cisd{};
    cisd.pSysMem = cubeI;
    g_pd3dDevice->CreateBuffer(&cibd, &cisd, &g_unitCubeIB);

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

    D3D11_RASTERIZER_DESC rwd{};
    rwd.FillMode        = D3D11_FILL_WIREFRAME;
    rwd.CullMode        = D3D11_CULL_NONE;
    rwd.DepthClipEnable = TRUE;
    g_pd3dDevice->CreateRasterizerState(&rwd, &g_rasterWire);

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

    return true;
}

void CleanupPipeline() {
    g_Chunks.clear();
    if (g_animalIB)           { g_animalIB->Release();           g_animalIB = nullptr; }
    if (g_animalVB)           { g_animalVB->Release();           g_animalVB = nullptr; }
    if (g_unitCubeIB)         { g_unitCubeIB->Release();         g_unitCubeIB = nullptr; }
    if (g_unitCubeVB)         { g_unitCubeVB->Release();         g_unitCubeVB = nullptr; }
    if (g_samplerLinear)      { g_samplerLinear->Release();      g_samplerLinear = nullptr; }
    if (g_blendAlpha)         { g_blendAlpha->Release();         g_blendAlpha = nullptr; }
    if (g_rasterWire)         { g_rasterWire->Release();         g_rasterWire = nullptr; }
    if (g_rasterNoCull)       { g_rasterNoCull->Release();       g_rasterNoCull = nullptr; }
    if (g_rasterSolid)        { g_rasterSolid->Release();        g_rasterSolid = nullptr; }
    if (g_depthDisabledState) { g_depthDisabledState->Release(); g_depthDisabledState = nullptr; }
    if (g_depthReadOnlyState) { g_depthReadOnlyState->Release(); g_depthReadOnlyState = nullptr; }
    if (g_depthDefaultState)  { g_depthDefaultState->Release();  g_depthDefaultState = nullptr; }
    if (g_postCB)             { g_postCB->Release();             g_postCB = nullptr; }
    if (g_voxelCB)            { g_voxelCB->Release();            g_voxelCB = nullptr; }
    if (g_inputLayout)        { g_inputLayout->Release();        g_inputLayout = nullptr; }
    if (g_psPost)             { g_psPost->Release();             g_psPost = nullptr; }
    if (g_psSky)              { g_psSky->Release();              g_psSky = nullptr; }
    if (g_vsScreen)           { g_vsScreen->Release();           g_vsScreen = nullptr; }
    if (g_psWater)            { g_psWater->Release();            g_psWater = nullptr; }
    if (g_psVoxel)            { g_psVoxel->Release();            g_psVoxel = nullptr; }
    if (g_vsVoxel)            { g_vsVoxel->Release();            g_vsVoxel = nullptr; }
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
        case WM_MOUSEWHEEL:
            g_MouseWheelDelta += GET_WHEEL_DELTA_WPARAM(wParam);
            return 0;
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
    wc.lpszClassName = L"VoxelCraftInfiniteClass";
    RegisterClassExW(&wc);

    g_ScreenWidth  = static_cast<UINT>(1280 * mainScale);
    g_ScreenHeight = static_cast<UINT>(720 * mainScale);

    HWND hwnd = CreateWindowW(
        wc.lpszClassName,
        L"VoxelCraft Infinite Shaders - Mundo Infinito + Animales + Agua 100%",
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

    int   renderDist     = 5;
    float timeOfDay      = 0.22f;
    bool  autoDayCycle   = false;
    float godRayStrength = 0.85f;
    float sensitivity    = 0.0024f;
    bool  flyMode        = false;

    Vec3 playerPos(8.5f, 22.0f, 8.5f);
    float camYaw   = 0.45f;
    float camPitch = -0.06f;
    float velY     = 0.0f;
    bool  grounded = false;

    auto resetWorld = [&](uint32_t newSeed) {
        g_WorldSeed = newSeed;
        g_Chunks.clear();
        g_Animals.clear();
        playerPos = {8.5f, static_cast<float>(std::max(ComputeTerrainHeight(8, 8) + 2, kWaterLevel + 3)), 8.5f};
        velY = 0.0f;
        UpdateChunksAroundPlayer(playerPos, std::min(renderDist, 3), true);
    };
    resetWorld(g_WorldSeed);

    bool  playing      = false;
    int   selectedSlot = 0;
    const uint8_t hotbarBlocks[7] = { BLK_GRASS, BLK_DIRT, BLK_STONE, BLK_WOOD, BLK_SAND, BLK_GOLD, BLK_WATER };
    const char*   hotbarNames[7]  = { "Cesped", "Tierra", "Piedra", "Madera", "Arena", "Oro", "Agua" };
    const ImU32   hotbarCols[7]   = {
        IM_COL32(78, 158, 58, 255),
        IM_COL32(118, 79, 48, 255),
        IM_COL32(128, 133, 143, 255),
        IM_COL32(92, 59, 33, 255),
        IM_COL32(210, 194, 143, 255),
        IM_COL32(245, 199, 56, 255),
        IM_COL32(42, 148, 208, 255)
    };

    bool prevEsc = false, prevF = false, prevLmb = false, prevRmb = false;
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
            timeOfDay = fmodf(timeOfDay + dt * 0.015f, 1.0f);
        }

        bool curEsc = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        if (curEsc && !prevEsc && playing) setCursorLock(false);
        prevEsc = curEsc;

        bool curF = (GetAsyncKeyState('F') & 0x8000) != 0;
        if (curF && !prevF && playing) { flyMode = !flyMode; velY = 0.0f; }
        prevF = curF;

        for (int k = 0; k < 7; ++k) {
            if (GetAsyncKeyState('1' + k) & 0x8000) selectedSlot = k;
        }
        if (g_MouseWheelDelta != 0) {
            selectedSlot = (selectedSlot - (g_MouseWheelDelta > 0 ? 1 : -1) + 7) % 7;
            g_MouseWheelDelta = 0;
        }

        UpdateChunksAroundPlayer(playerPos, renderDist, false);
        UpdateAnimals(playerPos, dt);

        Vec3 eyePos(playerPos.x, playerPos.y + 1.52f, playerPos.z);
        Vec3 forwardVec(sinf(camYaw) * cosf(camPitch), sinf(camPitch), cosf(camYaw) * cosf(camPitch));
        RaycastHit targetHit{};

        bool inWater = (GetWorldBlock(
            static_cast<int>(floorf(playerPos.x)),
            static_cast<int>(floorf(playerPos.y + 0.5f)),
            static_cast<int>(floorf(playerPos.z))
        ) == BLK_WATER);

        if (playing && GetForegroundWindow() == hwnd) {
            POINT curPos{};
            GetCursorPos(&curPos);
            camYaw   += static_cast<float>(curPos.x - lastCenter.x) * sensitivity;
            camPitch -= static_cast<float>(curPos.y - lastCenter.y) * sensitivity;
            camPitch  = std::clamp(camPitch, -1.48f, 1.48f);
            SetCursorPos(lastCenter.x, lastCenter.y);

            forwardVec = Vec3(sinf(camYaw) * cosf(camPitch), sinf(camPitch), cosf(camYaw) * cosf(camPitch));
            Vec3 flatFwd = Normalize(Vec3(sinf(camYaw), 0.0f, cosf(camYaw)));
            Vec3 right   = Normalize(Cross({0.0f, 1.0f, 0.0f}, flatFwd));

            float moveSpeed = flyMode ? 16.0f : (inWater ? 3.8f : ((GetAsyncKeyState(VK_SHIFT) & 0x8000) ? 8.5f : 5.2f));
            Vec3 move;
            if (GetAsyncKeyState('W') & 0x8000) move = move + flatFwd;
            if (GetAsyncKeyState('S') & 0x8000) move = move - flatFwd;
            if (GetAsyncKeyState('D') & 0x8000) move = move + right;
            if (GetAsyncKeyState('A') & 0x8000) move = move - right;

            if (Dot(move, move) > 0.001f) {
                move = Normalize(move) * (moveSpeed * dt);
                Vec3 tryX(playerPos.x + move.x, playerPos.y, playerPos.z);
                if (flyMode || !PlayerIntersectsSolid(tryX)) playerPos.x = tryX.x;

                Vec3 tryZ(playerPos.x, playerPos.y, playerPos.z + move.z);
                if (flyMode || !PlayerIntersectsSolid(tryZ)) playerPos.z = tryZ.z;
            }

            if (flyMode) {
                if (GetAsyncKeyState(VK_SPACE) & 0x8000) playerPos.y += 12.0f * dt;
                if (GetAsyncKeyState(VK_SHIFT) & 0x8000) playerPos.y -= 12.0f * dt;
                playerPos.y = std::clamp(playerPos.y, 2.0f, static_cast<float>(kChunkHeight) + 18.0f);
            } else if (inWater) {
                if (GetAsyncKeyState(VK_SPACE) & 0x8000)      velY = 4.2f;
                else if (GetAsyncKeyState(VK_SHIFT) & 0x8000) velY = -3.6f;
                else                                          velY = velY * 0.88f - 2.2f * dt;

                Vec3 tryY(playerPos.x, playerPos.y + velY * dt, playerPos.z);
                if (!PlayerIntersectsSolid(tryY)) playerPos.y = tryY.y;
                else velY = 0.0f;
            } else {
                if ((GetAsyncKeyState(VK_SPACE) & 0x8000) && grounded) {
                    velY = 7.6f;
                    grounded = false;
                }
                velY -= 20.0f * dt;
                Vec3 tryY(playerPos.x, playerPos.y + velY * dt, playerPos.z);
                if (!PlayerIntersectsSolid(tryY)) {
                    playerPos.y = tryY.y;
                    grounded = false;
                } else {
                    if (velY < 0.0f) grounded = true;
                    velY = 0.0f;
                }
            }

            eyePos = Vec3(playerPos.x, playerPos.y + 1.52f, playerPos.z);
            targetHit = RaycastVoxels(eyePos, Normalize(forwardVec), 6.5f);

            bool curLmb = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
            bool curRmb = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;

            if (curLmb && !prevLmb && targetHit.hit && targetHit.by > 0) {
                SetWorldBlock(targetHit.bx, targetHit.by, targetHit.bz, BLK_AIR);
            }
            if (curRmb && !prevRmb && targetHit.hit) {
                int px = targetHit.bx + targetHit.nx;
                int py = targetHit.by + targetHit.ny;
                int pz = targetHit.bz + targetHit.nz;
                if (py >= 1 && py < kChunkHeight && !IsSolidBlock(GetWorldBlock(px, py, pz))) {
                    SetWorldBlock(px, py, pz, hotbarBlocks[selectedSlot]);
                    if (!flyMode && hotbarBlocks[selectedSlot] != BLK_WATER && PlayerIntersectsSolid(playerPos)) {
                        SetWorldBlock(px, py, pz, BLK_AIR);
                    }
                }
            }
            prevLmb = curLmb;
            prevRmb = curRmb;
        }

        float sunAngle = (timeOfDay * 0.85f + 0.075f) * 3.14159265f;
        Vec3 sunDir = Normalize({ cosf(sunAngle), std::max(0.14f, sinf(sunAngle) * 0.82f), 0.55f });
        float sunHeight = std::clamp((sunDir.y - 0.14f) / 0.65f, 0.0f, 1.0f);

        auto lerpV4 = [](Vec4 a, Vec4 b, float t) -> Vec4 {
            return { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, 1.0f };
        };
        Vec4 sunColor   = lerpV4({1.00f, 0.72f, 0.42f, 1.0f}, {1.00f, 0.96f, 0.88f, 1.0f}, sunHeight);
        Vec4 skyHorizon = lerpV4({0.98f, 0.76f, 0.54f, 1.0f}, {0.68f, 0.84f, 0.98f, 1.0f}, sunHeight);
        Vec4 skyZenith  = lerpV4({0.34f, 0.42f, 0.66f, 1.0f}, {0.20f, 0.48f, 0.86f, 1.0f}, sunHeight);

        Vec3 camFwd   = Normalize(forwardVec);
        Vec3 camRight = Normalize(Cross({0.0f, 1.0f, 0.0f}, camFwd));
        Vec3 camUp    = Cross(camFwd, camRight);

        float aspect = static_cast<float>(g_ScreenWidth) / static_cast<float>(std::max<UINT>(1, g_ScreenHeight));
        float fovRad = 72.0f * (3.14159265f / 180.0f);
        Mat4 view     = Mat4::LookToLH(eyePos, camFwd, {0.0f, 1.0f, 0.0f});
        Mat4 proj     = Mat4::PerspectiveFovLH(fovRad, aspect, 0.08f, 240.0f);
        Mat4 viewProj = view * proj;

        Vec3 reflEye(eyePos.x, 2.0f * kWaterY - eyePos.y, eyePos.z);
        Vec3 reflFwd = Normalize(Vec3(camFwd.x, -camFwd.y, camFwd.z));
        Vec3 reflRight = Normalize(Cross({0.0f, 1.0f, 0.0f}, reflFwd));
        Vec3 reflUp = Cross(reflFwd, reflRight);
        Mat4 reflViewProj = Mat4::LookToLH(reflEye, reflFwd, {0.0f, 1.0f, 0.0f}) * proj;

        UINT animalIndexCount = UploadAnimalsMesh();
        float fogDist = static_cast<float>(renderDist * kChunkSize);
        bool eyeUnderwater = (GetWorldBlock(
            static_cast<int>(floorf(eyePos.x)),
            static_cast<int>(floorf(eyePos.y)),
            static_cast<int>(floorf(eyePos.z))
        ) == BLK_WATER) || (eyePos.y < kWaterY && inWater);

        auto drawSky = [&](const Vec3& fwd, const Vec3& rgt, const Vec3& up, float sunU, float sunV, float sunVis) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(g_pd3dDeviceContext->Map(g_postCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                auto* cb = static_cast<PostCB*>(m.pData);
                cb->sunScreenUV = {sunU, sunV, sunVis, godRayStrength};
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
                cb->underwater  = eyeUnderwater ? 1.0f : 0.0f;
                g_pd3dDeviceContext->Unmap(g_postCB, 0);
            }
            g_pd3dDeviceContext->OMSetDepthStencilState(g_depthDisabledState, 0);
            g_pd3dDeviceContext->RSSetState(g_rasterSolid);
            g_pd3dDeviceContext->IASetInputLayout(nullptr);
            g_pd3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            g_pd3dDeviceContext->VSSetShader(g_vsScreen, nullptr, 0);
            g_pd3dDeviceContext->PSSetShader(g_psSky, nullptr, 0);
            g_pd3dDeviceContext->PSSetConstantBuffers(0, 1, &g_postCB);
            g_pd3dDeviceContext->Draw(3, 0);
        };

        auto setVoxelCB = [&](const Mat4& world, const Mat4& vp, const Vec3& cPos, float clipAbove) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(g_pd3dDeviceContext->Map(g_voxelCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                auto* cb = static_cast<VoxelCB*>(m.pData);
                cb->world          = world.Transpose();
                cb->viewProj       = vp.Transpose();
                cb->reflViewProj   = reflViewProj.Transpose();
                cb->sunDir         = {sunDir.x, sunDir.y, sunDir.z, 0};
                cb->sunColor       = sunColor;
                cb->skyHorizon     = skyHorizon;
                cb->skyZenith      = skyZenith;
                cb->camPos         = {cPos.x, cPos.y, cPos.z, 0};
                cb->waterY         = kWaterY;
                cb->clipAboveWater = clipAbove;
                cb->timeSec        = timeSec;
                cb->fogDist        = fogDist;
                g_pd3dDeviceContext->Unmap(g_voxelCB, 0);
            }
        };

        auto drawWorldGeometry = [&](const Mat4& vp, const Vec3& cPos, float clipAbove) {
            g_pd3dDeviceContext->OMSetDepthStencilState(g_depthDefaultState, 0);
            g_pd3dDeviceContext->RSSetState(g_rasterSolid);
            g_pd3dDeviceContext->IASetInputLayout(g_inputLayout);
            g_pd3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            g_pd3dDeviceContext->VSSetShader(g_vsVoxel, nullptr, 0);
            g_pd3dDeviceContext->VSSetConstantBuffers(0, 1, &g_voxelCB);
            g_pd3dDeviceContext->PSSetShader(g_psVoxel, nullptr, 0);
            g_pd3dDeviceContext->PSSetConstantBuffers(0, 1, &g_voxelCB);

            setVoxelCB(Mat4::Identity(), vp, cPos, clipAbove);

            UINT stride = sizeof(VoxelVertex), offset = 0;
            for (const auto& kv : g_Chunks) {
                const Chunk& ch = *kv.second;
                if (ch.solidVB && ch.solidIB && ch.solidIndexCount > 0) {
                    g_pd3dDeviceContext->IASetVertexBuffers(0, 1, &ch.solidVB, &stride, &offset);
                    g_pd3dDeviceContext->IASetIndexBuffer(ch.solidIB, DXGI_FORMAT_R32_UINT, 0);
                    g_pd3dDeviceContext->DrawIndexed(ch.solidIndexCount, 0, 0);
                }
            }

            if (animalIndexCount > 0) {
                g_pd3dDeviceContext->IASetVertexBuffers(0, 1, &g_animalVB, &stride, &offset);
                g_pd3dDeviceContext->IASetIndexBuffer(g_animalIB, DXGI_FORMAT_R32_UINT, 0);
                g_pd3dDeviceContext->DrawIndexed(animalIndexCount, 0, 0);
            }
        };

        const float clearCol[4] = {0, 0, 0, 1};
        g_pd3dDeviceContext->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);

        // PASS 1: Reflejo planar del agua
        if (!eyeUnderwater) {
            UINT rw = std::max<UINT>(1, g_ScreenWidth / 2);
            UINT rh = std::max<UINT>(1, g_ScreenHeight / 2);
            D3D11_VIEWPORT rvp{ 0.0f, 0.0f, static_cast<float>(rw), static_cast<float>(rh), 0.0f, 1.0f };
            g_pd3dDeviceContext->RSSetViewports(1, &rvp);
            g_pd3dDeviceContext->OMSetRenderTargets(1, &g_reflectRTV, g_reflectDepthDSV);
            g_pd3dDeviceContext->ClearRenderTargetView(g_reflectRTV, clearCol);
            g_pd3dDeviceContext->ClearDepthStencilView(g_reflectDepthDSV, D3D11_CLEAR_DEPTH, 1.0f, 0);

            drawSky(reflFwd, reflRight, reflUp, 0.5f, 0.5f, 0.0f);
            drawWorldGeometry(reflViewProj, reflEye, 1.0f);
        }

        // PASS 2: Escena principal
        D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(g_ScreenWidth), static_cast<float>(g_ScreenHeight), 0.0f, 1.0f };
        g_pd3dDeviceContext->RSSetViewports(1, &vp);
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_sceneRTV, g_depthStencilView);
        g_pd3dDeviceContext->ClearRenderTargetView(g_sceneRTV, clearCol);
        g_pd3dDeviceContext->ClearDepthStencilView(g_depthStencilView, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

        Vec4 sunClip = viewProj.TransformPoint(eyePos + sunDir * 100.0f);
        float sunVis = (sunClip.w > 0.01f) ? 1.0f : 0.0f;
        float sunU = sunVis ? ((sunClip.x / sunClip.w) * 0.5f + 0.5f) : 0.5f;
        float sunV = sunVis ? (0.5f - (sunClip.y / sunClip.w) * 0.5f) : 0.5f;

        drawSky(camFwd, camRight, camUp, sunU, sunV, sunVis);
        drawWorldGeometry(viewProj, eyePos, 0.0f);

        // PASS 3: Agua 100% realista
        {
            float blendFactor[4] = {0, 0, 0, 0};
            g_pd3dDeviceContext->OMSetBlendState(g_blendAlpha, blendFactor, 0xFFFFFFFF);
            g_pd3dDeviceContext->OMSetDepthStencilState(g_depthReadOnlyState, 0);
            g_pd3dDeviceContext->RSSetState(g_rasterNoCull);
            g_pd3dDeviceContext->PSSetShader(g_psWater, nullptr, 0);
            g_pd3dDeviceContext->PSSetShaderResources(0, 1, &g_reflectSRV);
            g_pd3dDeviceContext->PSSetSamplers(0, 1, &g_samplerLinear);
            setVoxelCB(Mat4::Identity(), viewProj, eyePos, 0.0f);

            UINT stride = sizeof(VoxelVertex), offset = 0;
            for (const auto& kv : g_Chunks) {
                const Chunk& ch = *kv.second;
                if (ch.waterVB && ch.waterIB && ch.waterIndexCount > 0) {
                    g_pd3dDeviceContext->IASetVertexBuffers(0, 1, &ch.waterVB, &stride, &offset);
                    g_pd3dDeviceContext->IASetIndexBuffer(ch.waterIB, DXGI_FORMAT_R32_UINT, 0);
                    g_pd3dDeviceContext->DrawIndexed(ch.waterIndexCount, 0, 0);
                }
            }
            ID3D11ShaderResourceView* nullSRV = nullptr;
            g_pd3dDeviceContext->PSSetShaderResources(0, 1, &nullSRV);
            g_pd3dDeviceContext->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        }

        // Resaltado del bloque seleccionado
        if (playing && targetHit.hit) {
            UINT stride = sizeof(VoxelVertex), offset = 0;
            g_pd3dDeviceContext->OMSetDepthStencilState(g_depthDefaultState, 0);
            g_pd3dDeviceContext->RSSetState(g_rasterWire);
            g_pd3dDeviceContext->IASetVertexBuffers(0, 1, &g_unitCubeVB, &stride, &offset);
            g_pd3dDeviceContext->IASetIndexBuffer(g_unitCubeIB, DXGI_FORMAT_R32_UINT, 0);
            g_pd3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
            g_pd3dDeviceContext->PSSetShader(g_psVoxel, nullptr, 0);
            Mat4 boxM = Mat4::Scaling(1.006f, 1.006f, 1.006f) * Mat4::Translation(targetHit.bx - 0.003f, targetHit.by - 0.003f, targetHit.bz - 0.003f);
            setVoxelCB(boxM, viewProj, eyePos, 0.0f);
            g_pd3dDeviceContext->DrawIndexed(24, 0, 0);
        }

        // PASS 4: Post-procesado (God Rays + Submarino + ACES)
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->OMSetDepthStencilState(g_depthDisabledState, 0);
        g_pd3dDeviceContext->RSSetState(g_rasterSolid);
        g_pd3dDeviceContext->IASetInputLayout(nullptr);
        g_pd3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        g_pd3dDeviceContext->VSSetShader(g_vsScreen, nullptr, 0);
        g_pd3dDeviceContext->PSSetShader(g_psPost, nullptr, 0);
        g_pd3dDeviceContext->PSSetConstantBuffers(0, 1, &g_postCB);
        g_pd3dDeviceContext->PSSetShaderResources(0, 1, &g_sceneSRV);
        g_pd3dDeviceContext->PSSetSamplers(0, 1, &g_samplerLinear);
        g_pd3dDeviceContext->Draw(3, 0);

        ID3D11ShaderResourceView* nullSRV = nullptr;
        g_pd3dDeviceContext->PSSetShaderResources(0, 1, &nullSRV);

        // PASS 5: HUD & Menú
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        ImDrawList* bg = ImGui::GetBackgroundDrawList();
        ImVec2 sc(static_cast<float>(g_ScreenWidth) * 0.5f, static_cast<float>(g_ScreenHeight) * 0.5f);

        if (playing) {
            bg->AddLine(ImVec2(sc.x - 8, sc.y), ImVec2(sc.x + 8, sc.y), IM_COL32(255, 255, 255, 220), 1.8f);
            bg->AddLine(ImVec2(sc.x, sc.y - 8), ImVec2(sc.x, sc.y + 8), IM_COL32(255, 255, 255, 220), 1.8f);
        }

        ImGui::SetNextWindowPos(ImVec2(14, 14), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.52f);
        ImGui::Begin("##McHUD", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs);
        ImGui::Text("VoxelCraft Infinite  |  %.0f FPS", io.Framerate);
        ImGui::Text("XYZ: %.1f / %.1f / %.1f  |  Chunks: %zu  |  Animales: %zu", playerPos.x, playerPos.y, playerPos.z, g_Chunks.size(), g_Animals.size());
        if (flyMode)       ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.0f, 1.0f), "[MODO VUELO ACTIVO - F]");
        else if (inWater)  ImGui::TextColored(ImVec4(0.35f, 0.90f, 1.0f, 1.0f), "[NADANDO]");
        ImGui::End();

        // Hotbar (7 bloques)
        const float slotSize = 50.0f * mainScale;
        const float gap = 6.0f * mainScale;
        const float barW = 7 * slotSize + 6 * gap + 16.0f * mainScale;
        const float barH = slotSize + 24.0f * mainScale;
        ImVec2 barMin(sc.x - barW * 0.5f, static_cast<float>(g_ScreenHeight) - barH - 18.0f * mainScale);
        ImVec2 barMax(barMin.x + barW, barMin.y + barH);
        bg->AddRectFilled(barMin, barMax, IM_COL32(14, 16, 22, 190), 12.0f);
        bg->AddRect(barMin, barMax, IM_COL32(255, 255, 255, 45), 12.0f, 0, 1.0f);

        for (int i = 0; i < 7; ++i) {
            ImVec2 sMin(barMin.x + 8.0f * mainScale + i * (slotSize + gap), barMin.y + 8.0f * mainScale);
            ImVec2 sMax(sMin.x + slotSize, sMin.y + slotSize);
            bool sel = (i == selectedSlot);
            bg->AddRectFilled(sMin, sMax, sel ? IM_COL32(255, 255, 255, 42) : IM_COL32(255, 255, 255, 14), 8.0f);
            bg->AddRect(sMin, sMax, sel ? IM_COL32(255, 245, 220, 235) : IM_COL32(255, 255, 255, 35), 8.0f, 0, sel ? 2.0f : 1.0f);
            bg->AddRectFilled(sMin + ImVec2(10 * mainScale, 10 * mainScale), sMax - ImVec2(10 * mainScale, 10 * mainScale), hotbarCols[i], 4.0f);
        }
        const char* selName = hotbarNames[selectedSlot];
        ImVec2 snSize = ImGui::CalcTextSize(selName);
        bg->AddText(ImVec2(sc.x - snSize.x * 0.5f, barMax.y - 16.0f * mainScale), IM_COL32(245, 248, 255, 235), selName);

        if (!playing) {
            ImGui::SetNextWindowPos(sc, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            ImGui::SetNextWindowSize(ImVec2(430 * mainScale, 420 * mainScale), ImGuiCond_Always);
            ImGui::SetNextWindowBgAlpha(0.80f);
            if (ImGui::Begin("##McMenu", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar)) {
                ImGui::Text("VOXELCRAFT INFINITE SHADERS");
                ImGui::Separator();
                ImGui::Spacing();
                ImGui::BulletText("W A S D : Caminar / Nadar  |  F : Volar");
                ImGui::BulletText("Espacio : Saltar / Subir  |  Shift : Correr / Bajar");
                ImGui::BulletText("Clic Izq : Romper  |  Clic Der : Colocar");
                ImGui::BulletText("1-7 / Rueda : Bloques  |  ESC : Pausa");
                ImGui::Spacing();
                ImGui::SliderFloat("Hora del Dia", &timeOfDay, 0.0f, 1.0f, "%.2f");
                ImGui::Checkbox("Ciclo Dia/Atardecer automatico", &autoDayCycle);
                ImGui::SliderInt("Distancia Chunks", &renderDist, 3, 7);
                ImGui::SliderFloat("God Rays", &godRayStrength, 0.0f, 1.8f, "%.2f");
                ImGui::SliderFloat("Sensibilidad", &sensitivity, 0.0008f, 0.0060f, "%.4f");
                ImGui::Spacing();
                if (ImGui::Button("Generar Nuevo Mundo (Nueva Semilla)", ImVec2(-1.0f, 32.0f * mainScale))) {
                    resetWorld(g_WorldSeed + 7919u);
                }
                ImGui::Spacing();
                if (ImGui::Button("Jugar", ImVec2(-1.0f, 38.0f * mainScale))) {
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
