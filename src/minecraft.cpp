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
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <string>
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

    static Mat4 OrthoLH(float width, float height, float zn, float zf) {
        Mat4 r;
        r.m[0][0] = 2.0f / width;
        r.m[1][1] = 2.0f / height;
        r.m[2][2] = 1.0f / (zf - zn);
        r.m[3][2] = -zn / (zf - zn);
        r.m[3][3] = 1.0f;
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

struct Frustum {
    Vec4 planes[6]{};

    static Frustum Extract(const Mat4& vp) {
        Frustum f;
        f.planes[0] = { vp.m[0][3] + vp.m[0][0], vp.m[1][3] + vp.m[1][0], vp.m[2][3] + vp.m[2][0], vp.m[3][3] + vp.m[3][0] };
        f.planes[1] = { vp.m[0][3] - vp.m[0][0], vp.m[1][3] - vp.m[1][0], vp.m[2][3] - vp.m[2][0], vp.m[3][3] - vp.m[3][0] };
        f.planes[2] = { vp.m[0][3] + vp.m[0][1], vp.m[1][3] + vp.m[1][1], vp.m[2][3] + vp.m[2][1], vp.m[3][3] + vp.m[3][1] };
        f.planes[3] = { vp.m[0][3] - vp.m[0][1], vp.m[1][3] - vp.m[1][1], vp.m[2][3] - vp.m[2][1], vp.m[3][3] - vp.m[3][1] };
        f.planes[4] = { vp.m[0][2],              vp.m[1][2],              vp.m[2][2],              vp.m[3][2]              };
        f.planes[5] = { vp.m[0][3] - vp.m[0][2], vp.m[1][3] - vp.m[1][2], vp.m[2][3] - vp.m[2][2], vp.m[3][3] - vp.m[3][2] };
        for (auto& p : f.planes) {
            float len = sqrtf(p.x * p.x + p.y * p.y + p.z * p.z);
            if (len > 1e-6f) {
                p.x /= len; p.y /= len; p.z /= len; p.w /= len;
            }
        }
        return f;
    }

    bool IntersectsSphere(const Vec3& c, float r) const {
        for (const auto& p : planes) {
            if (p.x * c.x + p.y * c.y + p.z * c.z + p.w < -r) return false;
        }
        return true;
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
ID3D11Texture2D*          g_sceneCopyTex         = nullptr;
ID3D11ShaderResourceView* g_sceneCopySRV         = nullptr;
ID3D11Texture2D*          g_depthStencilBuffer   = nullptr;
ID3D11DepthStencilView*   g_depthStencilView     = nullptr;
ID3D11DepthStencilView*   g_depthReadOnlyDSV     = nullptr;
ID3D11ShaderResourceView* g_depthSRV             = nullptr;

ID3D11Texture2D*          g_shadowTex            = nullptr;
ID3D11DepthStencilView*   g_shadowDSV            = nullptr;
ID3D11ShaderResourceView* g_shadowSRV            = nullptr;
int                       g_shadowSize           = 2048;

ID3D11Texture2D*          g_bloomBrightTex       = nullptr;
ID3D11RenderTargetView*   g_bloomBrightRTV       = nullptr;
ID3D11ShaderResourceView* g_bloomBrightSRV       = nullptr;
ID3D11Texture2D*          g_bloomPingTex         = nullptr;
ID3D11RenderTargetView*   g_bloomPingRTV         = nullptr;
ID3D11ShaderResourceView* g_bloomPingSRV         = nullptr;
ID3D11Texture2D*          g_bloomPongTex         = nullptr;
ID3D11RenderTargetView*   g_bloomPongRTV         = nullptr;
ID3D11ShaderResourceView* g_bloomPongSRV         = nullptr;

ID3D11Texture2D*          g_reflectTex           = nullptr;
ID3D11RenderTargetView*   g_reflectRTV           = nullptr;
ID3D11ShaderResourceView* g_reflectSRV           = nullptr;
ID3D11Texture2D*          g_reflectDepthBuf      = nullptr;
ID3D11DepthStencilView*   g_reflectDepthDSV      = nullptr;

ID3D11DepthStencilState*  g_depthDefaultState      = nullptr;
ID3D11DepthStencilState*  g_depthReadOnlyState     = nullptr;
ID3D11DepthStencilState*  g_depthLessEqualReadOnly = nullptr;
ID3D11DepthStencilState*  g_depthDisabledState     = nullptr;
ID3D11RasterizerState*    g_rasterSolid            = nullptr;
ID3D11RasterizerState*    g_rasterNoCull           = nullptr;
ID3D11RasterizerState*    g_rasterShadow           = nullptr;
ID3D11RasterizerState*    g_rasterWire             = nullptr;
ID3D11BlendState*         g_blendAlpha             = nullptr;
ID3D11SamplerState*       g_samplerLinear          = nullptr;
ID3D11SamplerState*       g_samplerPoint           = nullptr;
ID3D11SamplerState*       g_samplerShadowCmp       = nullptr;
ID3D11SamplerState*       g_samplerBlockWrap       = nullptr;

ID3D11Texture2D*          g_blockAlbedoTex         = nullptr;
ID3D11ShaderResourceView* g_blockAlbedoSRV         = nullptr;
ID3D11Texture2D*          g_blockNHTex             = nullptr;
ID3D11ShaderResourceView* g_blockNHSRV             = nullptr;

ID3D11VertexShader*       g_vsVoxel                = nullptr;
ID3D11VertexShader*       g_vsShadow               = nullptr;
ID3D11PixelShader*        g_psShadow               = nullptr;
ID3D11PixelShader*        g_psVoxel                = nullptr;
ID3D11PixelShader*        g_psWater                = nullptr;
ID3D11VertexShader*       g_vsWeather              = nullptr;
ID3D11PixelShader*        g_psWeather              = nullptr;
ID3D11VertexShader*       g_vsScreen               = nullptr;
ID3D11VertexShader*       g_vsSky                  = nullptr;
ID3D11PixelShader*        g_psSky                  = nullptr;
ID3D11PixelShader*        g_psBloomBright          = nullptr;
ID3D11PixelShader*        g_psBloomBlurH           = nullptr;
ID3D11PixelShader*        g_psBloomBlurV           = nullptr;
ID3D11PixelShader*        g_psPost                 = nullptr;
ID3D11InputLayout*        g_inputLayout            = nullptr;
ID3D11Buffer*             g_voxelCB                = nullptr;
ID3D11Buffer*             g_postCB                 = nullptr;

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
    Mat4 world;
    Mat4 viewProj;
    Mat4 reflViewProj;
    Mat4 lightViewProj;
    Vec4 sunDir;       // xyz = active light dir, w = wetness/rain
    Vec4 sunColor;     // rgb = light radiance, w = shadowStrength
    Vec4 skyHorizon;   // rgb = horizon, w = nightFactor
    Vec4 skyZenith;    // rgb = zenith, w = timeSec
    Vec4 camPos;       // xyz = eye, w = waterY
    Vec4 torchPos;     // xyz = handheld/lantern pos, w = torchIntensity
    Vec4 renderParams; // x = clipAboveWater, y = fogDist, z = invShadowRes, w = shadowPcfMode
    Vec4 projParams;   // x = nearZ, y = farZ, z = invScreenW, w = invScreenH
    Vec4 lodInnerClip; // x=minX, y=maxX, z=minZ, w=maxZ (desactivado si x >= y)
    Vec4 lodOuterClip; // x=minX, y=maxX, z=minZ, w=maxZ
    Vec4 weatherParams;// x=snowStrength, y=windX, z=windZ, w=rainStrength
};

struct alignas(16) PostCB {
    Vec4 sunScreenUV;  // xy = uv, z = visible, w = godRayStrength
    Vec4 camForward;
    Vec4 camRight;
    Vec4 camUp;
    Vec4 sunDir;       // xyz = dir to sun, w = rainStrength
    Vec4 sunColor;
    Vec4 skyHorizon;
    Vec4 skyZenith;    // rgb = zenith, w = nightFactor
    Vec4 postSettings; // x = aspect, y = tanHalfFov, z = timeSec, w = underwater
    Vec4 postExtras;   // x = bloomStrength, y = fxaaEnabled, z = rainStrength, w = volClouds
};

// ============================================================
// HLSL SHADERS (BSL / Complementary Style PBR + Shadows + Volumetric Sky)
// ============================================================
const char* kVoxelShaders = R"HLSL(
cbuffer CB : register(b0) {
    matrix World;
    matrix ViewProj;
    matrix ReflViewProj;
    matrix LightViewProj;
    float4 SunDir;       // w = wetness
    float4 SunColor;     // w = shadowStrength
    float4 SkyHorizon;   // w = nightFactor
    float4 SkyZenith;    // w = timeSec
    float4 CamPos;       // w = waterY
    float4 TorchPos;     // w = torchIntensity
    float4 RenderParams; // x = clipAbove, y = fogDist, z = invShadowRes, w = pcfMode
    float4 ProjParams;   // x = nearZ, y = farZ, z = invW, w = invH
    float4 LodInnerClip; // x=minX, y=maxX, z=minZ, w=maxZ
    float4 LodOuterClip; // x=minX, y=maxX, z=minZ, w=maxZ
    float4 WeatherParams;// x=snowStrength, y=windX, z=windZ, w=rainStrength
};

Texture2D              ReflectTex             : register(t0);
Texture2D<float>       ShadowMap              : register(t1);
Texture2D              SceneCopyTex           : register(t2);
Texture2D<float>       DepthTex               : register(t3);
Texture2DArray         BlockAlbedoArray       : register(t4);
Texture2DArray         BlockNormalHeightArray : register(t5);
SamplerState           LinearSamp             : register(s0);
SamplerComparisonState ShadowCmp              : register(s1);
SamplerState           PointSamp              : register(s2);
SamplerState           BlockSamp              : register(s3);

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

float vnoise2(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    return lerp(lerp(hash12(i), hash12(i + float2(1, 0)), f.x),
                lerp(hash12(i + float2(0, 1)), hash12(i + float2(1, 1)), f.x), f.y);
}

float3 ApplyWindDisplacement(float3 p, float2 uv, float matId) {
    float t = SkyZenith.w;
    if (matId >= 8.5f && matId <= 11.5f && uv.y < 0.55f) {
        float gust = sin(t * 2.2f + p.x * 0.65f + p.z * 0.45f) + 0.45f * sin(t * 4.3f + p.x * 1.4f);
        p.x += gust * 0.065f * (1.0f - uv.y);
        p.z += gust * 0.045f * (1.0f - uv.y);
    } else if (matId >= 4.5f && matId <= 5.5f) {
        float leafWave = sin(t * 1.85f + p.x * 0.9f + p.y * 0.7f + p.z * 0.8f);
        p.x += leafWave * 0.038f;
        p.y += cos(t * 2.1f + p.x * 1.1f + p.z) * 0.018f;
    }
    return p;
}

PS_IN VS(VS_IN input) {
    PS_IN output;
    float3 p = ApplyWindDisplacement(input.pos, input.uv, input.matId);
    float4 wp = mul(float4(p, 1.0f), World);
    output.worldPos  = wp.xyz;
    output.pos       = mul(wp, ViewProj);
    output.worldNorm = normalize(mul(input.norm, (float3x3)World));
    output.col       = input.col;
    output.uv        = input.uv;
    output.matId     = input.matId;
    return output;
}

PS_IN VS_Shadow(VS_IN input) {
    PS_IN output;
    float3 p = ApplyWindDisplacement(input.pos, input.uv, input.matId);
    float4 wp = mul(float4(p, 1.0f), World);
    output.worldPos  = wp.xyz;
    output.pos       = mul(wp, LightViewProj);
    output.worldNorm = normalize(mul(input.norm, (float3x3)World));
    output.col       = input.col;
    output.uv        = input.uv;
    output.matId     = input.matId;
    return output;
}

void PS_Shadow(PS_IN input) {
    int m = (int)(input.matId + 0.5f);
    if (m == 5) {
        if (BlockAlbedoArray.Sample(BlockSamp, float3(input.uv, 5.0f)).a < 0.38f) discard;
    } else if (m == 9) {
        float bid = floor(input.uv.x * 6.0f);
        float x = frac(input.uv.x * 6.0f) - 0.5f;
        float h = 1.0f - input.uv.y;
        float hMax = 0.76f + 0.20f * sin(bid * 2.3f + 0.7f);
        float bend = sin(bid * 2.7f) * 0.20f * h * h;
        float halfW = 0.27f * saturate(1.0f - h / hMax);
        if (h > hMax || abs(x - bend) > halfW) discard;
    } else if (m == 10 || m == 11) {
        float2 d = input.uv - float2(0.5f, 0.32f);
        float stem = (abs(input.uv.x - 0.5f) < 0.045f && input.uv.y > 0.34f) ? 1.0f : 0.0f;
        float petal = (length(d) < 0.17f) ? 1.0f : 0.0f;
        if (stem < 0.5f && petal < 0.5f) discard;
    }
}

float ComputeSoftShadow(float3 wp, float3 N) {
    float camDist = length(wp - CamPos.xyz);
    if (camDist > 84.0f) return 1.0f;

    float4 sc = mul(float4(wp + N * 0.065f, 1.0f), LightViewProj);
    if (sc.w <= 1e-5f) return 1.0f;
    float2 suv = float2(sc.x / sc.w * 0.5f + 0.5f, 0.5f - sc.y / sc.w * 0.5f);
    float sDepth = sc.z / sc.w - 0.00075f;
    if (suv.x < 0.01f || suv.x > 0.99f || suv.y < 0.01f || suv.y > 0.99f || sDepth < 0.0f || sDepth > 1.0f) {
        return 1.0f;
    }

    float txl = RenderParams.z;
    float sh = 0.0f;
    if (RenderParams.w >= 1.5f) {
        [unroll]
        for (int dy = -1; dy <= 1; ++dy) {
            [unroll]
            for (int dx = -1; dx <= 1; ++dx) {
                sh += ShadowMap.SampleCmpLevelZero(ShadowCmp, suv + float2(dx, dy) * txl * 1.25f, sDepth);
            }
        }
        sh /= 9.0f;
    } else if (RenderParams.w >= 0.5f) {
        float2 o = float2(txl * 0.95f, txl * 0.95f);
        sh += ShadowMap.SampleCmpLevelZero(ShadowCmp, suv + float2(-o.x, -o.y), sDepth);
        sh += ShadowMap.SampleCmpLevelZero(ShadowCmp, suv + float2( o.x, -o.y), sDepth);
        sh += ShadowMap.SampleCmpLevelZero(ShadowCmp, suv + float2(-o.x,  o.y), sDepth);
        sh += ShadowMap.SampleCmpLevelZero(ShadowCmp, suv + float2( o.x,  o.y), sDepth);
        sh *= 0.25f;
    } else {
        sh = ShadowMap.SampleCmpLevelZero(ShadowCmp, suv, sDepth);
    }

    float fade = smoothstep(68.0f, 84.0f, camDist);
    return lerp(sh, 1.0f, fade);
}

float4 PS_Voxel(PS_IN input) : SV_TARGET {
    if (RenderParams.x > 0.5f && input.worldPos.y < CamPos.w - 0.08f) discard;
    float2 wpXZ = input.worldPos.xz;
    if (LodInnerClip.x < LodInnerClip.y && wpXZ.x > LodInnerClip.x && wpXZ.x < LodInnerClip.y && wpXZ.y > LodInnerClip.z && wpXZ.y < LodInnerClip.w) discard;
    if (wpXZ.x < LodOuterClip.x || wpXZ.x > LodOuterClip.y || wpXZ.y < LodOuterClip.z || wpXZ.y > LodOuterClip.w) discard;

    int m = (int)(input.matId + 0.5f);

    if (m == 9) {
        float bid = floor(input.uv.x * 6.0f);
        float x = frac(input.uv.x * 6.0f) - 0.5f;
        float h = 1.0f - input.uv.y;
        float hMax = 0.76f + 0.20f * sin(bid * 2.3f + 0.7f);
        float bend = sin(bid * 2.7f) * 0.20f * h * h;
        float halfW = 0.27f * saturate(1.0f - h / hMax);
        if (h > hMax || abs(x - bend) > halfW) discard;
    }
    if (m == 10 || m == 11) {
        float2 d = input.uv - float2(0.5f, 0.32f);
        float stem = (abs(input.uv.x - 0.5f) < 0.045f && input.uv.y > 0.34f) ? 1.0f : 0.0f;
        float petal = (length(d) < 0.17f) ? 1.0f : 0.0f;
        if (stem < 0.5f && petal < 0.5f) discard;
    }

    // Luciérnagas nocturnas emissivas (m == 15)
    if (m == 15) {
        return float4(1.35f, 2.35f, 0.45f, 1.0f);
    }

    float3 N_geom = normalize(input.worldNorm);
    float3 T_geom = (abs(N_geom.y) > 0.7f) ? float3(1.0f, 0.0f, 0.0f) : normalize(cross(float3(0.0f, 1.0f, 0.0f), N_geom));
    float3 B_geom = cross(N_geom, T_geom);

    float3 baseCol = input.col.rgb;
    float ao = input.col.a;
    float rough = 0.80f;
    float metal = 0.0f;
    float3 emissive = float3(0.0f, 0.0f, 0.0f);
    float3 N = N_geom;
    float3 V = normalize(CamPos.xyz - input.worldPos);
    float camDist = length(CamPos.xyz - input.worldPos);

    if (m == 9) {
        float h = 1.0f - input.uv.y;
        float biomeTint = 0.86f + 0.26f * vnoise2(input.worldPos.xz * 0.05f);
        baseCol = lerp(float3(0.11f, 0.28f, 0.07f), float3(0.42f * biomeTint, 0.64f, 0.16f), pow(h, 0.75f));
        rough = 0.52f;
    } else if (m == 10 || m == 11) {
        float2 d = input.uv - float2(0.5f, 0.32f);
        float petal = (length(d) < 0.17f) ? 1.0f : 0.0f;
        if (petal > 0.5f) {
            baseCol = (length(d) < 0.06f) ? float3(1.0f, 0.85f, 0.2f) : ((m == 10) ? float3(0.98f, 0.98f, 0.95f) : float3(0.95f, 0.22f, 0.25f));
        } else {
            baseCol = float3(0.20f, 0.48f, 0.16f);
        }
        rough = 0.62f;
    } else if (m == 12) {
        float grain = hash12(floor(input.uv * 32.0f) + floor(input.worldPos.xz) * 0.13f);
        baseCol = input.col.rgb * (0.90f + grain * 0.14f);
        rough = 0.78f;
    } else {
        float slice = (float)clamp(m, 0, 14);
        float2 sampleUV = input.uv;

        // Parallax Occlusion Mapping (POM 5 pasos) para relieve real 3D en texturas HD 256x256
        if (camDist < 28.0f && m != 5) {
            float pomStrength = (m == 3 || m == 4 || m == 14) ? 0.048f : ((m == 2 || m == 1 || m == 6) ? 0.032f : 0.020f);
            pomStrength *= (1.0f - smoothstep(14.0f, 28.0f, camDist));
            float3 viewTS = float3(dot(V, T_geom), dot(V, B_geom), max(abs(dot(V, N_geom)), 0.18f));
            float2 pDelta = (viewTS.xy / viewTS.z) * pomStrength * 0.20f;
            float2 curUV = sampleUV;
            float curLayer = 1.0f;
            float prevH = 1.0f, curH = 1.0f;
            [unroll]
            for (int stepIdx = 0; stepIdx < 5; ++stepIdx) {
                curUV -= pDelta;
                curLayer -= 0.20f;
                prevH = curH;
                curH = BlockNormalHeightArray.SampleLevel(BlockSamp, float3(curUV, slice), 0).a;
                if (curH >= curLayer) {
                    float afterH = curH - curLayer;
                    float beforeH = prevH - (curLayer + 0.20f);
                    float w = saturate(afterH / max(afterH - beforeH, 1e-4f));
                    sampleUV = curUV + pDelta * w;
                    break;
                }
                sampleUV = curUV;
            }
        }

        float4 texAlb = BlockAlbedoArray.Sample(BlockSamp, float3(sampleUV, slice));
        if (m == 5 && texAlb.a < 0.36f) discard;

        float4 texNH = BlockNormalHeightArray.Sample(BlockSamp, float3(sampleUV, slice));
        float2 nXY = texNH.rg * 2.0f - 1.0f;
        float nZ = sqrt(saturate(1.0f - dot(nXY, nXY)));
        float normScale = (m == 3 || m == 4 || m == 14) ? 1.35f : 1.15f;
        N = normalize(T_geom * (nXY.x * normScale) + B_geom * (nXY.y * normScale) + N_geom * nZ);

        float worldVar = 0.88f + 0.22f * vnoise2(input.worldPos.xz * 0.075f + input.worldPos.y * 0.04f);
        baseCol = texAlb.rgb * worldVar;
        rough = clamp(texNH.b, 0.06f, 0.96f);
        ao *= lerp(0.58f, 1.0f, texNH.a);

        // Variación estacional en bosques de hojas (tonos dorados/otoñales en parches)
        if (m == 5) {
            float autumnPatch = smoothstep(0.60f, 0.78f, vnoise2(input.worldPos.xz * 0.014f + float2(3.1f, 8.4f)));
            float3 autumnCol = float3(baseCol.g * 1.48f, baseCol.g * 0.74f, baseCol.b * 0.24f);
            baseCol = lerp(baseCol, autumnCol, autumnPatch * 0.85f * (1.0f - WeatherParams.x * 0.5f));
        }

        if (m == 8) {
            metal = 0.90f;
        } else if (m == 13) {
            if (texAlb.a > 0.5f) {
                emissive = float3(2.90f, 1.85f, 0.72f) * texNH.a;
            } else {
                metal = 0.78f;
            }
        }
    }

    // Acumulación dinámica de nieve y escarcha por clima [Intensidad Nieve] o altitud alpina
    float highSnow = smoothstep(38.0f, 42.5f, input.worldPos.y);
    float localSnow = saturate(max(WeatherParams.x, highSnow * 0.92f)) * step(CamPos.w + 0.15f, input.worldPos.y);
    if (localSnow > 0.01f && m != 13 && m != 15 && m != 12) {
        float3 snowAlb = BlockAlbedoArray.SampleLevel(BlockSamp, float3(input.uv, 7.0f), 0).rgb;
        if (m == 5) {
            float frost = saturate(localSnow * 1.15f * smoothstep(0.22f, 0.68f, (N_geom.y * 0.35f + 0.45f) * (0.7f + 0.3f * vnoise2(input.worldPos.xz * 0.45f))));
            baseCol = lerp(baseCol, snowAlb * 0.98f, frost);
            rough = lerp(rough, 0.42f, frost);
        } else if (m == 9) {
            float tipMask = smoothstep(0.20f, 0.78f, 1.0f - input.uv.y) * smoothstep(0.20f, 0.85f, localSnow);
            baseCol = lerp(baseCol, snowAlb, tipMask * 0.88f);
            rough = lerp(rough, 0.45f, tipMask);
        } else if (m != 7 && N_geom.y > 0.40f) {
            float cov = smoothstep(0.10f, 0.78f, localSnow + 0.15f * vnoise2(input.worldPos.xz * 0.25f));
            baseCol = lerp(baseCol, snowAlb, cov);
            rough = lerp(rough, 0.38f, cov);
            N = normalize(lerp(N, N_geom, cov * 0.55f));
        } else if (N_geom.y <= 0.40f && (m == 1 || m == 2 || m == 3 || m == 6)) {
            float edge = 0.20f * localSnow + 0.09f * vnoise2(float2(input.worldPos.x + input.worldPos.z, input.uv.x * 4.0f));
            float rimMask = (1.0f - smoothstep(edge - 0.04f, edge + 0.02f, input.uv.y)) * smoothstep(0.12f, 0.55f, localSnow);
            baseCol = lerp(baseCol, snowAlb, rimMask);
            rough = lerp(rough, 0.40f, rimMask);
        }
    }

    // Convertir albedo sRGB a espacio lineal HDR
    float3 albedo = pow(max(baseCol, 1e-4f), 2.2f);
    float3 L = normalize(SunDir.xyz);
    float3 H = normalize(V + L);
    float night = SkyHorizon.w;
    float rain = SunDir.w;

    // Oscurecimiento húmedo cerca de la orilla del agua y charcos con ondas de gotas de lluvia
    float nearShore = smoothstep(CamPos.w + 0.55f, CamPos.w - 0.15f, input.worldPos.y) * step(CamPos.w - 0.6f, input.worldPos.y);
    float puddle = 0.0f;
    if (rain > 0.02f && N_geom.y > 0.65f && input.worldPos.y > CamPos.w - 0.05f && localSnow < 0.45f) {
        puddle = smoothstep(0.46f - rain * 0.18f, 0.70f - rain * 0.12f, vnoise2(input.worldPos.xz * 0.18f)) * rain;
        albedo *= lerp(1.0f, 0.60f, saturate(rain * 0.48f + puddle * 0.35f));
        rough = lerp(rough, 0.07f, puddle);
        float3 wetN = float3(0.0f, 1.0f, 0.0f);
        if (puddle > 0.06f && camDist < 36.0f) {
            float2 rp = input.worldPos.xz * 1.45f;
            float2 cid = floor(rp);
            float2 cf = frac(rp) - 0.5f;
            float ph = frac(hash12(cid) + SkyZenith.w * 1.35f);
            float d = length(cf) - ph * 0.45f;
            float ring = sin(d * 46.0f) * exp(-abs(d) * 18.0f) * (1.0f - ph);
            float2 rDir = normalize(cf + 1e-4f);
            wetN = normalize(float3(rDir.x * ring * 0.32f, 1.0f, rDir.y * ring * 0.32f));
        }
        N = normalize(lerp(N, wetN, puddle * 0.90f));
    } else if (nearShore > 0.01f && (m == 6 || m == 2 || m == 3)) {
        albedo *= lerp(1.0f, 0.66f, nearShore);
        rough = lerp(rough, 0.25f, nearShore * 0.7f);
    }

    float NdotV = max(dot(N, V), 1e-4f);
    float NdotL = (m >= 9 && m <= 11) ? 0.78f : max(dot(N, L), 0.0f);
    float NdotH = max(dot(N, H), 0.0f);

    float shadow = (RenderParams.x > 0.5f) ? lerp(0.45f, 1.0f, NdotL) : ComputeSoftShadow(input.worldPos, N_geom);
    shadow = lerp(1.0f, shadow, SunColor.w * (1.0f - rain * 0.55f));

    // Cook-Torrance especular GGX simplificado para oro, bloques húmedos y relieves
    float3 F0 = lerp(float3(0.04f, 0.04f, 0.04f), albedo, metal);
    float a = max(rough * rough, 0.02f);
    float a2 = a * a;
    float denom = NdotH * NdotH * (a2 - 1.0f) + 1.0f;
    float D = a2 / max(3.14159f * denom * denom, 1e-4f);
    float3 F = F0 + (1.0f - F0) * pow(saturate(1.0f - NdotV), 5.0f);
    float3 spec = (D * F * 0.28f) * SunColor.rgb * NdotL * shadow;

    // Subsurface Scattering (luz dorada intensa filtrada a través de hojas, pasto y flores)
    float3 sss = float3(0.0f, 0.0f, 0.0f);
    if (m == 5 || (m >= 9 && m <= 11)) {
        float backLit = pow(saturate(dot(-V, L)), 2.8f);
        sss = albedo * SunColor.rgb * (0.18f + backLit * 1.55f) * (0.28f + 0.72f * shadow) * (1.0f - night * 0.85f);
    }

    // Iluminación ambiental hemisférica contrastada (sombras azuladas vs sol dorado)
    float3 skyHorLin = pow(max(SkyHorizon.rgb, 1e-4f), 2.2f);
    float3 skyZenLin = pow(max(SkyZenith.rgb, 1e-4f), 2.2f);
    float3 irrUp = skyHorLin * 0.18f + skyZenLin * 0.34f;
    float3 irrDown = lerp(float3(0.024f, 0.028f, 0.044f), float3(0.008f, 0.012f, 0.026f), night);
    float3 amb = lerp(irrDown, irrUp, N.y * 0.5f + 0.5f) * (1.0f - rain * 0.25f);

    float3 R = reflect(-V, N);
    float3 envRefl = lerp(skyHorLin, skyZenLin, saturate(R.y * 0.7f));
    float envMask = max(metal * 0.75f, puddle * 0.65f);

    float3 directDiff = (1.0f - F) * (1.0f - metal) * albedo * SunColor.rgb * NdotL * shadow;
    float3 lit = (albedo * (1.0f - metal) * amb + directDiff + spec + sss + envRefl * F * envMask) * ao + emissive;

    // Antorcha / iluminación cálida portátil en [L]
    if (TorchPos.w > 0.01f) {
        float3 toT = TorchPos.xyz - input.worldPos;
        float td = length(toT);
        if (td < 17.5f) {
            float3 tl = toT / max(td, 1e-3f);
            float tndotl = (m >= 9 && m <= 11) ? 0.75f : saturate(dot(N, tl) * 0.82f + 0.18f);
            float atten = pow(saturate(1.0f - td / 17.5f), 2.0f);
            float flicker = 0.94f + 0.06f * sin(SkyZenith.w * 11.5f + sin(SkyZenith.w * 19.0f));
            lit += albedo * float3(2.85f, 1.72f, 0.74f) * tndotl * atten * TorchPos.w * flicker * (0.45f + 0.55f * ao);
        }
    }

    // Cáusticas submarinas nítidas y absorción de luz en agua
    if (input.worldPos.y < CamPos.w) {
        float depth = saturate((CamPos.w - input.worldPos.y) / 7.5f);
        float t = SkyZenith.w;
        float c1 = sin(input.worldPos.x * 3.1f + t * 2.2f + sin(input.worldPos.z * 2.3f - t * 1.7f));
        float c2 = cos(input.worldPos.z * 3.5f - t * 1.9f + cos(input.worldPos.x * 2.1f + t * 1.5f));
        float caustics = pow(saturate((c1 * c2) * 0.5f + 0.5f), 4.2f) * (1.0f - depth * 0.65f);
        lit += SunColor.rgb * caustics * 0.55f * (0.35f + 0.65f * shadow);
        float3 waterAbsorb = lerp(float3(0.025f, 0.14f, 0.22f), float3(0.01f, 0.03f, 0.06f), night);
        lit = lerp(lit, waterAbsorb, depth * 0.74f);
    }

    // Niebla atmosférica con perspectiva aérea (bruma azulada en sombras + halo dorado hacia el sol)
    float dist = length(input.worldPos - CamPos.xyz);
    float fog = saturate((dist - RenderParams.y * 0.28f) / max(RenderParams.y * 0.76f, 1.0f));
    float sunAlign = pow(max(dot(-V, L), 0.0f), 3.2f);
    float3 sunTint = SunColor.rgb / max(max(SunColor.r, SunColor.g), max(SunColor.b, 1.0f));
    float3 coolMist = lerp(skyHorLin * 0.75f, skyZenLin * 0.95f + float3(0.04f, 0.03f, 0.07f), 0.38f);
    float3 warmHaze = lerp(skyHorLin, sunTint * 1.05f, 0.52f);
    float3 fogCol = lerp(coolMist, warmHaze, sunAlign * (1.0f - rain * 0.7f));
    lit = lerp(lit, fogCol, fog * fog * 0.86f);

    return float4(max(lit, 0.0f), 1.0f);
}

float4 PS_Water(PS_IN input) : SV_TARGET {
    float3 wp = input.worldPos;
    float2 wpXZ = wp.xz;
    if (LodInnerClip.x < LodInnerClip.y && wpXZ.x > LodInnerClip.x && wpXZ.x < LodInnerClip.y && wpXZ.y > LodInnerClip.z && wpXZ.y < LodInnerClip.w) discard;
    if (wpXZ.x < LodOuterClip.x || wpXZ.x > LodOuterClip.y || wpXZ.y < LodOuterClip.z || wpXZ.y > LodOuterClip.w) discard;
    float3 V = normalize(CamPos.xyz - wp);
    float3 L = normalize(SunDir.xyz);
    float t = SkyZenith.w;
    float night = SkyHorizon.w;
    float rain = SunDir.w;

    // 6 octavas de olas cruzadas para reflejos líquidos estilo SEUS al atardecer
    float2 p = wp.xz;
    float w1 = sin(p.x * 1.6f + p.y * 0.9f + t * 1.7f);
    float w2 = cos(p.x * 2.9f - p.y * 2.4f - t * 2.1f);
    float w3 = sin(p.x * 5.2f + p.y * 4.7f + t * 2.8f) * 0.48f;
    float w4 = cos(p.x * 9.5f - p.y * 8.2f + t * 3.5f) * 0.28f;
    float w5 = sin(p.x * 4.5f + p.y * 8.5f + t * 2.4f) * 0.32f;
    float w6 = cos(p.x * 11.5f - p.y * 15.0f - t * 3.8f) * 0.16f;
    float waterCamDistEst = length(wp - CamPos.xyz);
    float rainRipple = 0.0f;
    if (rain > 0.02f && waterCamDistEst < 55.0f) {
        [unroll]
        for (int rl = 0; rl < 2; ++rl) {
            float2 rp = p * (rl == 0 ? 1.35f : 2.15f) + float2(rl * 3.7f, rl * 5.1f);
            float2 cid = floor(rp);
            float2 cf = frac(rp) - 0.5f;
            float ph = frac(hash12(cid) + t * (rl == 0 ? 1.15f : 1.45f));
            float rad = ph * 0.48f;
            float d = length(cf) - rad;
            float ring = sin(d * 48.0f) * exp(-abs(d) * 18.0f) * (1.0f - ph);
            rainRipple += ring * rain * (1.0f - smoothstep(28.0f, 55.0f, waterCamDistEst)) * 0.95f;
        }
    }

    float nx = (w1 * 0.30f + w2 * 0.26f + w3 * 0.20f + w4 * 0.16f + w5 * 0.22f + w6 * 0.14f + rainRipple) * 0.098f;
    float nz = (w2 * 0.30f - w1 * 0.24f + w4 * 0.20f - w3 * 0.16f + w5 * 0.28f - w6 * 0.18f - rainRipple * 0.85f) * 0.098f;
    float3 N = normalize(float3(nx, 1.0f, nz));
    if (CamPos.y < CamPos.w) N = -N;

    float2 screenUV = input.pos.xy * ProjParams.zw;
    float rawSceneD = DepthTex.SampleLevel(PointSamp, screenUV, 0);
    float zn = ProjParams.x, zf = ProjParams.y;
    float sceneLinZ = (zn * zf) / max(zf - rawSceneD * (zf - zn), 1e-4f);
    float waterLinZ = (zn * zf) / max(zf - input.pos.z * (zf - zn), 1e-4f);
    float waterDepth = max(0.0f, sceneLinZ - waterLinZ);
    float waterCamDist = length(wp - CamPos.xyz);
    if (waterCamDist > 110.0f) waterDepth = max(waterDepth, 4.0f);

    // Refracción óptica real usando copia de escena + verificación contra objetos sobresaliendo del agua
    float2 refrOffset = float2(N.x, N.z) * 0.024f * saturate(waterDepth * 0.75f);
    float2 refrUV = saturate(screenUV + refrOffset);
    float refrD = DepthTex.SampleLevel(PointSamp, refrUV, 0);
    if (refrD < input.pos.z) refrUV = screenUV;
    float3 refrCol = SceneCopyTex.SampleLevel(LinearSamp, refrUV, 0).rgb;

    // Absorción Beer-Lambert (turquesa de día -> lago oscuro espejo al atardecer y de noche)
    float lowSun = saturate(1.0f - L.y * 2.3f) * (1.0f - night);
    float3 absorption = exp(-waterDepth * float3(0.46f, 0.16f, 0.10f));
    float3 shallowTint = lerp(float3(0.035f, 0.24f, 0.30f), float3(0.010f, 0.026f, 0.045f), saturate(night + lowSun * 0.65f));
    float3 deepCol = lerp(float3(0.010f, 0.055f, 0.11f), float3(0.003f, 0.008f, 0.020f), saturate(night + lowSun * 0.75f));
    float3 refrTinted = lerp(refrCol, refrCol * 0.65f + shallowTint * 0.35f, saturate(waterDepth * 0.35f));
    float3 underwater = lerp(deepCol, refrTinted, absorption);

    // Reflejo planar del mundo + cielo (nítido sobre las olas, amortiguado en orillas)
    float4 reflClip = mul(float4(wp, 1.0f), ReflViewProj);
    float2 reflUV = float2(reflClip.x / reflClip.w * 0.5f + 0.5f, 0.5f - reflClip.y / reflClip.w * 0.5f);
    float reflDistort = lerp(0.004f, 0.026f, saturate(waterDepth * 0.6f));
    float2 distortUV = saturate(reflUV + float2(N.x, N.z) * reflDistort);
    float3 reflCol = (CamPos.y >= CamPos.w) ? (ReflectTex.Sample(LinearSamp, distortUV).rgb * 0.94f) : deepCol;

    float ndotv = max(dot(N, V), 0.0f);
    float fresnel = saturate(0.025f + 0.975f * pow(1.0f - ndotv, 4.6f));

    // Camino de oro líquido del sol sobre las olas + destellos especulares
    float shadow = ComputeSoftShadow(wp, float3(0, 1, 0));
    float3 H = normalize(L + V);
    float specSharp = pow(max(dot(N, H), 0.0f), 320.0f) * 3.4f;
    float specPath = pow(max(dot(N, H), 0.0f), 44.0f) * (0.22f + lowSun * 0.34f);
    float3 sunGlint = SunColor.rgb * (specSharp + specPath) * lerp(0.18f, 1.0f, shadow);

    // Espuma blanca orgánica en orillas poco profundas y bordes de bloques
    float foamNoise = sin(wp.x * 4.5f + t * 2.4f) * cos(wp.z * 4.5f - t * 2.1f) * 0.5f + 0.5f;
    float foamMask = smoothstep(0.32f, 0.02f, waterDepth) * smoothstep(0.50f, 0.85f, foamNoise);
    foamMask *= (1.0f - smoothstep(45.0f, 75.0f, waterCamDist));
    float3 foamCol = lerp(float3(0.78f, 0.88f, 0.94f), float3(0.18f, 0.24f, 0.34f), night) * (0.4f + 0.6f * shadow);

    float reflMix = saturate(fresnel * 0.86f + 0.07f);
    float3 col = lerp(underwater, reflCol, reflMix) + sunGlint;
    col = lerp(col, foamCol, foamMask * 0.55f);

    float3 skyHorLin = pow(max(SkyHorizon.rgb, 1e-4f), 2.2f);
    float3 skyZenLin = pow(max(SkyZenith.rgb, 1e-4f), 2.2f);
    float dist = length(wp - CamPos.xyz);
    float fog = saturate((dist - RenderParams.y * 0.28f) / max(RenderParams.y * 0.76f, 1.0f));
    float sunAlign = pow(max(dot(-V, L), 0.0f), 3.2f);
    float3 sunTint = SunColor.rgb / max(max(SunColor.r, SunColor.g), max(SunColor.b, 1.0f));
    float3 coolMist = lerp(skyHorLin * 0.75f, skyZenLin * 0.95f + float3(0.04f, 0.03f, 0.07f), 0.38f);
    float3 warmHaze = lerp(skyHorLin, sunTint * 1.05f, 0.52f);
    float3 fogCol = lerp(coolMist, warmHaze, sunAlign * (1.0f - rain * 0.7f));
    col = lerp(col, fogCol, fog * fog * 0.86f);

    float outAlpha = (CamPos.y >= CamPos.w) ? 1.0f : saturate(lerp(0.45f, 0.94f, fresnel) + fog * 0.45f);
    return float4(max(col, 0.0f), outAlpha);
}

struct WEATHER_OUT {
    float4 pos   : SV_POSITION;
    float2 uv    : TEXCOORD0;
    float  kind  : TEXCOORD1;
    float  alpha : TEXCOORD2;
    float3 tint  : TEXCOORD3;
};

float whash(uint n) {
    n = (n << 13u) ^ n;
    uint m = (n * (n * n * 15731u + 789221u) + 1376312589u) & 0x7fffffffu;
    return float(m) / 2147483647.0f;
}

WEATHER_OUT VS_Weather(uint vid : SV_VertexID) {
    WEATHER_OUT o;
    uint pid = vid / 6u;
    uint corner = vid % 6u;

    float2 quadC[6] = {
        float2(-1.0f, -1.0f), float2( 1.0f, -1.0f), float2( 1.0f,  1.0f),
        float2(-1.0f, -1.0f), float2( 1.0f,  1.0f), float2(-1.0f,  1.0f)
    };
    float2 quadUV[6] = {
        float2(0.0f, 1.0f), float2(1.0f, 1.0f), float2(1.0f, 0.0f),
        float2(0.0f, 1.0f), float2(1.0f, 0.0f), float2(0.0f, 0.0f)
    };
    float2 cOff = quadC[corner];
    o.uv = quadUV[corner];

    float snowW = WeatherParams.x;
    float rainW = WeatherParams.w;
    float totalW = snowW + rainW;
    if (totalW < 0.01f || whash(pid * 29u + 7u) > saturate(totalW * 1.05f)) {
        o.pos = float4(0.0f, 0.0f, 2.0f, 1.0f);
        o.kind = 0.0f; o.alpha = 0.0f; o.tint = float3(0,0,0);
        return o;
    }

    float rSel = whash(pid * 17u + 3u);
    bool isSnow = (rSel * totalW < snowW);
    o.kind = isSnow ? 1.0f : 0.0f;

    float t = SkyZenith.w;
    float3 seedP = float3(whash(pid * 3u + 1u), whash(pid * 3u + 2u), whash(pid * 3u + 5u));
    float3 boxSize = float3(36.0f, 22.0f, 36.0f);
    float3 boxMin  = CamPos.xyz - boxSize * 0.5f;

    float3 vel;
    if (isSnow) {
        float spd = 1.45f + whash(pid * 11u) * 1.15f;
        float swayX = sin(t * 1.25f + float(pid) * 0.37f) * 0.65f + WeatherParams.y * 1.4f;
        float swayZ = cos(t * 1.05f + float(pid) * 0.53f) * 0.65f + WeatherParams.z * 1.4f;
        vel = float3(swayX, -spd, swayZ);
    } else {
        float spd = 17.5f + whash(pid * 11u) * 6.5f;
        vel = float3(WeatherParams.y * 2.4f, -spd, WeatherParams.z * 2.4f);
    }

    float3 worldOffset = seedP * boxSize + vel * t - boxMin;
    float3 partPos = boxMin + frac(worldOffset / boxSize) * boxSize;
    partPos.y = max(partPos.y, CamPos.w + 0.10f);

    float3 toPart = partPos - CamPos.xyz;
    float dist = length(toPart);
    float3 fwd = (dist > 1e-3f) ? (toPart / dist) : float3(0.0f, 0.0f, 1.0f);

    float distFade = smoothstep(18.0f, 10.5f, dist) * smoothstep(0.35f, 1.15f, dist);
    float night = SkyHorizon.w;

    float3 worldPos;
    if (isSnow) {
        float3 refUp = (abs(fwd.y) > 0.96f) ? float3(0.0f, 0.0f, 1.0f) : float3(0.0f, 1.0f, 0.0f);
        float3 side = normalize(cross(refUp, fwd));
        float3 up   = cross(fwd, side);
        float baseR = 0.032f + whash(pid * 13u) * 0.046f;
        float bokehScale = baseR * (1.0f + saturate(1.0f - dist / 4.2f) * 1.35f);
        worldPos = partPos + (side * cOff.x + up * cOff.y) * bokehScale;

        float sunDot = pow(max(dot(fwd, normalize(SunDir.xyz)), 0.0f), 3.0f);
        float3 baseSnow = float3(0.95f, 0.98f, 1.05f) * lerp(0.55f, 1.0f, 1.0f - night * 0.72f);
        o.tint = lerp(baseSnow, SunColor.rgb * 1.25f, sunDot * 0.72f * (1.0f - night));
        o.alpha = 0.90f * saturate(snowW) * distFade;
    } else {
        float3 up = normalize(-vel);
        float3 side = cross(up, fwd);
        side = (dot(side, side) < 1e-4f) ? float3(1.0f, 0.0f, 0.0f) : normalize(side);
        float halfW = 0.013f;
        float halfH = 0.40f + whash(pid * 13u) * 0.22f;
        worldPos = partPos + side * (cOff.x * halfW) + up * (cOff.y * halfH);

        float3 skyHorLin = pow(max(SkyHorizon.rgb, 1e-4f), 2.2f);
        o.tint = lerp(skyHorLin * 0.85f, float3(0.76f, 0.85f, 0.96f), 0.45f);
        o.alpha = 0.36f * saturate(rainW) * distFade;
    }

    o.pos = mul(float4(worldPos, 1.0f), ViewProj);
    return o;
}

float4 PS_Weather(WEATHER_OUT input) : SV_TARGET {
    float2 c = input.uv * 2.0f - 1.0f;
    float a = 0.0f;
    if (input.kind >= 0.5f) {
        float r2 = dot(c, c);
        if (r2 > 1.0f) discard;
        a = pow(saturate(1.0f - r2), 1.65f) * input.alpha;
    } else {
        a = pow(saturate((1.0f - abs(c.x)) * (1.0f - c.y * c.y)), 1.6f) * input.alpha;
    }
    return float4(input.tint, a);
}
)HLSL";

const char* kPostShaders = R"HLSL(
cbuffer PostCB : register(b0) {
    float4 SunScreenUV;  // xy = uv, z = visible, w = godRayStrength
    float4 CamForward;
    float4 CamRight;
    float4 CamUp;
    float4 SunDir;
    float4 SunColor;
    float4 SkyHorizon;
    float4 SkyZenith;    // w = nightFactor
    float4 PostSettings; // x = aspect, y = tanHalfFov, z = timeSec, w = underwater
    float4 PostExtras;   // x = bloomStrength, y = fxaaEnabled, z = rainStrength, w = volClouds
};

Texture2D        SceneTex     : register(t0);
Texture2D        BloomTex     : register(t1);
Texture2D<float> PostDepthTex : register(t2);
SamplerState     LinearSamp   : register(s0);
SamplerState     PointSamp    : register(s1);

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
    for (int i = 0; i < 3; ++i) {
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

VS_OUT VS_Sky(uint id : SV_VertexID) {
    VS_OUT o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 1.0f, 1.0f);
    o.uv = uv;
    return o;
}

float4 PS_Sky(VS_OUT input) : SV_TARGET {
    float2 ndc = float2(input.uv.x * 2.0f - 1.0f, 1.0f - input.uv.y * 2.0f);
    float3 rayDir = normalize(CamForward.xyz + CamRight.xyz * (ndc.x * PostSettings.x * PostSettings.y) + CamUp.xyz * (ndc.y * PostSettings.y));
    float3 L = normalize(SunDir.xyz);
    float t = PostSettings.z;
    float night = SkyZenith.w;
    float rain = PostExtras.z;

    float3 skyHorLin = pow(max(SkyHorizon.rgb, 1e-4f), 2.2f);
    float3 skyZenLin = pow(max(SkyZenith.rgb, 1e-4f), 2.2f);

    float h = saturate(rayDir.y);
    float lowSun = saturate(1.0f - max(L.y, 0.0f) * 2.4f) * (1.0f - night);
    float3 sky = lerp(skyHorLin, skyZenLin, pow(h, 0.48f));
    sky += float3(0.72f, 0.28f, 0.16f) * pow(1.0f - h, 2.8f) * lowSun * 0.35f;
    sky += skyHorLin * exp(-abs(rayDir.y) * 7.5f) * 0.24f;

    // Disco solar luminoso + halo Mie durante el día/ocaso, Luna + Estrellas de noche
    float3 sunTint = SunColor.rgb / max(max(SunColor.r, SunColor.g), max(SunColor.b, 1.0f));
    float sunAlign = max(dot(rayDir, L), 0.0f);
    if (night < 0.85f) {
        float dayFade = (1.0f - night) * (1.0f - rain * 0.78f);
        sky += sunTint * (pow(sunAlign, 18.0f) * 0.38f + pow(sunAlign, 4.5f) * 0.18f) * dayFade;
        sky += sunTint * smoothstep(0.9978f, 0.9992f, sunAlign) * 3.6f * dayFade;
    }
    if (night > 0.10f && rayDir.y > 0.01f) {
        float3 moonDir = normalize(-L + float3(0.0f, 0.45f, 0.15f));
        float moonDot = max(dot(rayDir, moonDir), 0.0f);
        sky += float3(0.55f, 0.72f, 1.0f) * (smoothstep(0.9978f, 0.9993f, moonDot) * 2.8f + pow(moonDot, 18.0f) * 0.18f) * night * (1.0f - rain * 0.85f);

        // Estrellas parpadeantes
        if (rain < 0.4f) {
            float2 starCell = floor(rayDir.xz / max(rayDir.y + 0.22f, 0.1f) * 195.0f);
            float sh = hash21(starCell);
            if (sh > 0.9935f) {
                float twinkle = 0.65f + 0.35f * sin(t * 2.6f + sh * 90.0f);
                sky += float3(0.85f, 0.92f, 1.0f) * night * twinkle * saturate(rayDir.y * 2.5f) * 1.4f;
            }
        }
    }

    // Capa 1: Cirros altos fibrosos teñidos por el atardecer + Capa 2: Cúmulos dramáticos
    if (PostExtras.w > 0.5f && rayDir.y > 0.015f) {
        if (rayDir.y > 0.02f) {
            float2 cUV = rayDir.xz / (rayDir.y + 0.16f) * float2(0.52f, 0.20f) + float2(t * 0.004f, t * 0.002f);
            cUV += float2(cloudFbm(cUV * 1.4f), cloudFbm(cUV * 1.4f + 7.1f)) * 0.45f;
            float cirrus = smoothstep(0.50f, 0.80f, cloudFbm(cUV * 1.6f)) * smoothstep(0.02f, 0.18f, rayDir.y) * (1.0f - rain * 0.7f);
            float3 cirrusCol = lerp(skyHorLin * 0.85f, sunTint * 1.15f, pow(sunAlign, 2.0f) * 0.75f + lowSun * 0.25f) * (1.0f - night * 0.85f);
            sky = lerp(sky, cirrusCol, cirrus * 0.48f);
        }

        float accumAlpha = 0.0f;
        float3 accumCol = float3(0.0f, 0.0f, 0.0f);
        float horizonFade = smoothstep(0.015f, 0.16f, rayDir.y);

        [unroll]
        for (int s = 0; s < 4; ++s) {
            float hFrac = (float)s / 3.0f;
            float sliceDist = (1.0f + hFrac * 0.28f) / (rayDir.y + 0.14f);
            float2 uv = rayDir.xz * sliceDist * 0.30f + float2(t * 0.012f, t * 0.005f);
            float n = cloudFbm(uv) - 0.16f * noise2(uv * 5.5f + float2(3.1f, 7.4f));
            float cov = lerp(0.48f, 0.34f, rain);
            float d = smoothstep(cov, cov + 0.24f, n) * (1.0f - hFrac * 0.32f) * horizonFade;
            if (d > 0.01f) {
                float2 sunStep = uv + L.xz * 0.16f;
                float lightSample = cloudFbm(sunStep) - 0.16f * noise2(sunStep * 5.5f + float2(3.1f, 7.4f));
                float powder = saturate(0.36f + (n - lightSample) * 2.8f + hFrac * 0.40f);

                float3 cloudShadow = lerp(float3(0.07f, 0.06f, 0.12f), skyZenLin * 0.42f, 0.45f);
                float3 cloudTop = lerp(float3(0.84f, 0.82f, 0.86f), sunTint * 1.25f, saturate(0.45f + lowSun * 0.45f));
                float3 litC = lerp(cloudShadow, cloudTop, powder);
                litC = lerp(litC, float3(0.20f, 0.24f, 0.32f), rain * 0.68f);
                litC = lerp(litC, float3(0.04f, 0.06f, 0.11f), night * 0.85f);
                litC += sunTint * pow(sunAlign, 7.0f) * (0.28f + lowSun * 0.42f) * (1.0f - night * 0.85f);

                float stepA = d * 0.45f * (1.0f - accumAlpha);
                accumCol += litC * stepA;
                accumAlpha += stepA;
            }
        }
        sky = sky * (1.0f - accumAlpha) + accumCol;
    }

    return float4(max(sky, 0.0f), 1.0f);
}

float4 PS_BloomBright(VS_OUT input) : SV_TARGET {
    float3 hdr = SceneTex.SampleLevel(LinearSamp, input.uv, 0).rgb;
    float luma = dot(hdr, float3(0.2126f, 0.7152f, 0.0722f));
    float threshold = 1.38f;
    float knee = 0.38f;
    float soft = clamp(luma - threshold + knee, 0.0f, 2.0f * knee);
    soft = (soft * soft) / (4.0f * knee + 1e-5f);
    float contrib = max(soft, luma - threshold) / max(luma, 1e-4f);
    return float4(hdr * max(contrib, 0.0f), 1.0f);
}

static const float kGaussW[5] = { 0.227027f, 0.1945946f, 0.1216216f, 0.054054f, 0.016216f };

float4 BlurPass(float2 uv, float2 dir) {
    uint tw, th;
    SceneTex.GetDimensions(tw, th);
    float2 texel = 1.0f / float2(max(tw, 1u), max(th, 1u));
    float3 res = SceneTex.SampleLevel(LinearSamp, uv, 0).rgb * kGaussW[0];
    [unroll]
    for (int i = 1; i < 5; ++i) {
        float2 off = dir * texel * (float)i * 1.45f;
        res += SceneTex.SampleLevel(LinearSamp, uv + off, 0).rgb * kGaussW[i];
        res += SceneTex.SampleLevel(LinearSamp, uv - off, 0).rgb * kGaussW[i];
    }
    return float4(res, 1.0f);
}

float4 PS_BloomBlurH(VS_OUT input) : SV_TARGET {
    return BlurPass(input.uv, float2(1.0f, 0.0f));
}

float4 PS_BloomBlurV(VS_OUT input) : SV_TARGET {
    return BlurPass(input.uv, float2(0.0f, 1.0f));
}

float3 ACESFilm(float3 x) {
    return saturate((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f));
}

float3 SampleToneBase(float2 uv, bool applyEffects) {
    float t = PostSettings.z;
    if (applyEffects && PostSettings.w > 0.5f) {
        uv.x += sin(uv.y * 18.0f + t * 3.5f) * 0.0035f;
        uv.y += cos(uv.x * 16.0f + t * 2.9f) * 0.0035f;
    }

    float3 hdr = SceneTex.SampleLevel(LinearSamp, saturate(uv), 0).rgb;
    hdr += BloomTex.SampleLevel(LinearSamp, saturate(uv), 0).rgb * PostExtras.x;

    if (PostSettings.w > 0.5f) {
        hdr = lerp(hdr * float3(0.42f, 0.80f, 0.96f), float3(0.02f, 0.14f, 0.24f), 0.36f);
    }

    if (applyEffects) {
        float2 vOff = uv - 0.5f;
        hdr *= saturate(1.0f - dot(vOff, vOff) * 0.24f);
    }

    // Gradación fílmica SEUS (sombras azul-petróleo frías + altas luces doradas cálidas)
    float lumaGrade = dot(hdr, float3(0.2126f, 0.7152f, 0.0722f));
    float3 shadowTint = float3(0.92f, 0.97f, 1.08f);
    float3 highTint   = float3(1.06f, 1.00f, 0.93f);
    hdr *= lerp(shadowTint, highTint, smoothstep(0.08f, 0.75f, lumaGrade));

    float3 mapped = ACESFilm(hdr * 1.12f);
    return pow(max(mapped, 1e-4f), 1.0f / 2.2f);
}

float3 ComputeGodRayOverlay(float2 uv) {
    if (SunScreenUV.z <= 0.5f || PostSettings.w >= 0.5f || SunScreenUV.w <= 0.01f || SkyZenith.w >= 0.85f) {
        return float3(0.0f, 0.0f, 0.0f);
    }
    float2 dSun = (uv - SunScreenUV.xy) * float2(PostSettings.x, 1.0f);
    float sunDistFade = exp(-dot(dSun, dSun) * 4.2f);
    if (sunDistFade < 0.005f) return float3(0.0f, 0.0f, 0.0f);

    float2 delta = (uv - SunScreenUV.xy) * (1.0f / 16.0f) * 0.78f;
    float2 suv = uv;
    float decay = 1.0f;
    float rays = 0.0f;
    [unroll]
    for (int i = 0; i < 16; ++i) {
        suv -= delta;
        float d = PostDepthTex.SampleLevel(PointSamp, saturate(suv), 0);
        float isSky = step(0.9994f, d);
        rays += isSky * decay * 0.014f;
        decay *= 0.935f;
    }
    float centerD = PostDepthTex.SampleLevel(PointSamp, saturate(uv), 0);
    float isCenterSky = step(0.9994f, centerD);
    float skyCap = lerp(1.0f, 0.38f, isCenterSky);

    float3 sunTint = SunColor.rgb / max(max(SunColor.r, SunColor.g), max(SunColor.b, 1.0f));
    return sunTint * rays * SunScreenUV.w * sunDistFade * skyCap * (1.0f - SkyZenith.w) * (1.0f - PostExtras.z * 0.85f);
}

float3 ComputeAnamorphicFlare(float2 uv) {
    if (SunScreenUV.z <= 0.5f || PostSettings.w >= 0.5f || SkyZenith.w >= 0.85f || PostExtras.z > 0.75f) {
        return float3(0.0f, 0.0f, 0.0f);
    }
    float2 sUV = SunScreenUV.xy;
    if (sUV.x < -0.25f || sUV.x > 1.25f || sUV.y < -0.25f || sUV.y > 1.25f) {
        return float3(0.0f, 0.0f, 0.0f);
    }

    float sunOpen = 0.0f;
    sunOpen += step(0.9994f, PostDepthTex.SampleLevel(PointSamp, saturate(sUV), 0));
    sunOpen += step(0.9994f, PostDepthTex.SampleLevel(PointSamp, saturate(sUV + float2( 0.008f,  0.0f)), 0));
    sunOpen += step(0.9994f, PostDepthTex.SampleLevel(PointSamp, saturate(sUV + float2(-0.008f,  0.0f)), 0));
    sunOpen += step(0.9994f, PostDepthTex.SampleLevel(PointSamp, saturate(sUV + float2( 0.0f,  0.008f)), 0));
    sunOpen += step(0.9994f, PostDepthTex.SampleLevel(PointSamp, saturate(sUV + float2( 0.0f, -0.008f)), 0));
    sunOpen *= 0.20f;
    if (sunOpen < 0.01f) return float3(0.0f, 0.0f, 0.0f);

    float2 d = uv - sUV;
    float streakWide = exp(-abs(d.y) * 34.0f) * exp(-abs(d.x) * 1.9f) * 0.34f;
    float streakCore = exp(-abs(d.y) * 105.0f) * exp(-abs(d.x) * 3.8f) * 0.42f;

    float2 dAsp = d * float2(PostSettings.x, 1.0f);
    float r = length(dAsp);
    float ring = exp(-pow(r - 0.24f, 2.0f) * 170.0f) * 0.10f;

    float2 gDist = (uv - (1.0f - sUV)) * float2(PostSettings.x, 1.0f);
    float ghost = exp(-dot(gDist, gDist) * 48.0f) * 0.12f;

    float3 sunTint = SunColor.rgb / max(max(SunColor.r, SunColor.g), max(SunColor.b, 1.0f));
    float visMul = sunOpen * (1.0f - SkyZenith.w) * (1.0f - PostExtras.z * 0.85f) * saturate(SunScreenUV.w * 0.85f + 0.25f);
    return sunTint * (streakWide + streakCore + ring + ghost) * visMul;
}

float4 PS_Post(VS_OUT input) : SV_TARGET {
    float3 center = SampleToneBase(input.uv, true);
    if (PostExtras.y >= 0.5f) {
        uint tw, th;
        SceneTex.GetDimensions(tw, th);
        float2 texel = 1.0f / float2(max(tw, 1u), max(th, 1u));

        float3 rgbNW = SampleToneBase(input.uv + float2(-1.0f, -1.0f) * texel, false);
        float3 rgbNE = SampleToneBase(input.uv + float2( 1.0f, -1.0f) * texel, false);
        float3 rgbSW = SampleToneBase(input.uv + float2(-1.0f,  1.0f) * texel, false);
        float3 rgbSE = SampleToneBase(input.uv + float2( 1.0f,  1.0f) * texel, false);

        float3 lumaVec = float3(0.299f, 0.587f, 0.114f);
        float lumaNW = dot(rgbNW, lumaVec);
        float lumaNE = dot(rgbNE, lumaVec);
        float lumaSW = dot(rgbSW, lumaVec);
        float lumaSE = dot(rgbSE, lumaVec);
        float lumaM  = dot(center, lumaVec);

        float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
        float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));
        if ((lumaMax - lumaMin) >= max(0.0312f, lumaMax * 0.125f)) {
            float2 dir;
            dir.x = -((lumaNW + lumaNE) - (lumaSW + lumaSE));
            dir.y =  ((lumaNW + lumaSW) - (lumaNE + lumaSE));
            float dirReduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * 0.03125f, 1.0f / 128.0f);
            float rcpDirMin = 1.0f / (min(abs(dir.x), abs(dir.y)) + dirReduce);
            dir = clamp(dir * rcpDirMin, -6.0f, 6.0f) * texel;

            float3 rgbA = 0.5f * (
                SampleToneBase(input.uv + dir * (1.0f / 3.0f - 0.5f), false) +
                SampleToneBase(input.uv + dir * (2.0f / 3.0f - 0.5f), false)
            );
            float3 rgbB = rgbA * 0.5f + 0.25f * (
                SampleToneBase(input.uv + dir * -0.5f, false) +
                SampleToneBase(input.uv + dir *  0.5f, false)
            );
            float lumaB = dot(rgbB, lumaVec);
            center = (lumaB < lumaMin || lumaB > lumaMax) ? rgbA : rgbB;
        }
    }

    float3 overlay = ComputeGodRayOverlay(input.uv) + ComputeAnamorphicFlare(input.uv);
    float3 finalCol = center + overlay * (1.0f - center * 0.65f);
    return float4(saturate(finalCol), 1.0f);
}
)HLSL";

// ============================================================
// Mundo Infinito Autogenerable por Chunks (16 x 72 x 16)
// ============================================================
constexpr int   kChunkSize   = 16;
constexpr int   kChunkHeight = 72;
constexpr int   kWaterLevel  = 14;
constexpr float kWaterY      = 14.85f;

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
    BLK_WATER        = 12,
    BLK_GLOWSTONE    = 13,
    BLK_PLANKS       = 14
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

    // Continentes amplios + cuencas de lagos + crestas alpinas dramáticas
    float cont   = Fbm2D(fx * 0.0095f, fz * 0.0095f, g_WorldSeed, 4);
    float hills  = Fbm2D(fx * 0.032f,  fz * 0.032f,  g_WorldSeed + 511u, 3);
    float ridgeN = Fbm2D(fx * 0.0115f, fz * 0.0115f, g_WorldSeed + 1999u, 4);
    float ridge  = 1.0f - fabsf(ridgeN * 2.0f - 1.0f);
    ridge = ridge * ridge * ridge;

    // Picos nevados monumentales que nacen de las cadenas montañosas
    float mtnMask = std::clamp((cont - 0.44f) * 2.4f, 0.0f, 1.0f);
    float mtn = mtnMask * mtnMask * (16.0f + ridge * 38.0f);

    // Valles escalonados y lagos serenos
    float lakeDip = std::clamp((0.40f - cont) * 3.0f, 0.0f, 1.0f);
    float h = 11.5f + cont * 15.5f + (hills - 0.5f) * 5.8f + mtn - lakeDip * 8.5f;
    return std::clamp(static_cast<int>(roundf(h)), 4, kChunkHeight - 14);
}

bool HasTreeTrunkAt(int wx, int wz, int& outHeight, int& outType) {
    uint32_t h = Hash2D(wx, wz, g_WorldSeed + 9001u);
    float forest = Fbm2D(wx * 0.016f, wz * 0.016f, g_WorldSeed + 777u, 2);
    uint32_t densityMod = (forest > 0.48f) ? 26u : 58u;
    if ((h % densityMod) != 0u) return false;

    int ground = ComputeTerrainHeight(wx, wz);
    if (ground <= kWaterLevel || ground >= 36) return false;

    for (int dx = -2; dx <= 2; ++dx) {
        for (int dz = -2; dz <= 2; ++dz) {
            if (dx == 0 && dz == 0) continue;
            uint32_t nh = Hash2D(wx + dx, wz + dz, g_WorldSeed + 9001u);
            if ((nh % densityMod) == 0u && nh > h) {
                return false;
            }
        }
    }

    // Bosques densos de pinos nórdicos escalonados en valles y laderas
    outType = (forest > 0.42f || ground >= 22) ? 1 : 0; // 1 = pino nórdico alto, 0 = roble frondoso
    outHeight = (outType == 1) ? (10 + static_cast<int>((h >> 8) % 6u)) : (5 + static_cast<int>((h >> 8) % 3u));
    return true;
}

void GenerateChunkData(Chunk& ch) {
    memset(ch.blocks, BLK_AIR, sizeof(ch.blocks));
    int baseX = ch.cx * kChunkSize;
    int baseZ = ch.cz * kChunkSize;

    int hGrid[kChunkSize + 2][kChunkSize + 2]{};
    for (int gx = -1; gx <= kChunkSize; ++gx) {
        for (int gz = -1; gz <= kChunkSize; ++gz) {
            hGrid[gx + 1][gz + 1] = ComputeTerrainHeight(baseX + gx, baseZ + gz);
        }
    }

    for (int lx = 0; lx < kChunkSize; ++lx) {
        for (int lz = 0; lz < kChunkSize; ++lz) {
            int wx = baseX + lx;
            int wz = baseZ + lz;
            int h = hGrid[lx + 1][lz + 1];

            int slope = std::max(
                std::max(abs(hGrid[lx + 2][lz + 1] - h), abs(hGrid[lx][lz + 1] - h)),
                std::max(abs(hGrid[lx + 1][lz + 2] - h), abs(hGrid[lx + 1][lz] - h))
            );
            float shoreVar = Fbm2D(wx * 0.07f, wz * 0.07f, g_WorldSeed + 2221u, 2);
            float coldN    = Fbm2D(wx * 0.0085f + 11.3f, wz * 0.0085f + 5.7f, g_WorldSeed + 6131u, 2);
            bool snowyBiome = (coldN < 0.35f);

            for (int y = 0; y <= h; ++y) {
                if (y == 0 || y < h - 3 || (slope >= 3 && h >= 24)) {
                    ch.blocks[lx][y][lz] = BLK_STONE;
                } else if (y < h) {
                    ch.blocks[lx][y][lz] = (h <= kWaterLevel) ? BLK_SAND : BLK_DIRT;
                } else {
                    if (h <= kWaterLevel) {
                        ch.blocks[lx][y][lz] = BLK_SAND;
                    } else if (h >= 40 || (snowyBiome && slope < 3)) {
                        ch.blocks[lx][y][lz] = (slope >= 3) ? BLK_STONE : BLK_SNOW;
                    } else if (h >= 34 && slope >= 2) {
                        ch.blocks[lx][y][lz] = BLK_STONE;
                    } else if (h == kWaterLevel + 1 && shoreVar > 0.56f) {
                        ch.blocks[lx][y][lz] = BLK_SAND;
                    } else {
                        ch.blocks[lx][y][lz] = BLK_GRASS;
                    }
                }
            }

            // Rellenar con agua hasta nivel del mar / lagos alpinos
            for (int y = h + 1; y <= kWaterLevel; ++y) {
                ch.blocks[lx][y][lz] = BLK_WATER;
            }

            // Faroles / cristales luminosos escasos en senderos naturales
            if (ch.blocks[lx][h][lz] == BLK_GRASS && h >= kWaterLevel + 2 && h + 2 < kChunkHeight) {
                uint32_t lh = Hash2D(wx, wz, g_WorldSeed + 5151u);
                if ((lh % 457u) == 0u) {
                    ch.blocks[lx][h + 1][lz] = BLK_WOOD;
                    ch.blocks[lx][h + 2][lz] = BLK_GLOWSTONE;
                }
            }

            // Praderas tupidas de pasto alto dorado y flores silvestres
            if (ch.blocks[lx][h][lz] == BLK_GRASS && ch.blocks[lx][h + 1][lz] == BLK_AIR && h >= kWaterLevel + 1 && h + 1 < kChunkHeight) {
                uint32_t fh = Hash2D(wx, wz, g_WorldSeed + 3333u);
                float meadow = Fbm2D(wx * 0.06f, wz * 0.06f, g_WorldSeed + 4111u, 2);
                uint32_t grassPct = (meadow > 0.42f) ? 46u : 22u;
                if ((fh % 100u) < grassPct) ch.blocks[lx][h + 1][lz] = BLK_TALLGRASS;
                else if ((fh % 47u) == 0u)  ch.blocks[lx][h + 1][lz] = BLK_FLOWER_WHITE;
                else if ((fh % 67u) == 0u)  ch.blocks[lx][h + 1][lz] = BLK_FLOWER_RED;
            }
        }
    }

    // Estampar bosques de pinos nórdicos escalonados y robles sin cortes entre chunks
    for (int wx = baseX - 3; wx < baseX + kChunkSize + 3; ++wx) {
        for (int wz = baseZ - 3; wz < baseZ + kChunkSize + 3; ++wz) {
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

            if (treeType == 1) {
                // Pino nórdico de pisos marcados (silueta icónica al atardecer)
                int crownDepth = std::min(treeH - 3, 9);
                for (int dy = -crownDepth; dy <= 2; ++dy) {
                    int by = topY + dy;
                    if (by < 1 || by >= kChunkHeight) continue;
                    int rad = 0;
                    if (dy == 2)       rad = 0;
                    else if (dy == 1)  rad = 1;
                    else if (dy == 0)  rad = 0;
                    else if (dy == -1) rad = 2;
                    else if (dy == -2) rad = 1;
                    else if (dy == -3) rad = 2;
                    else if (dy == -4) rad = 1;
                    else if (dy == -5) rad = 3;
                    else if (dy == -6) rad = 1;
                    else if (dy == -7) rad = 3;
                    else if (dy == -8) rad = 2;
                    else               rad = 1;

                    for (int ox = -rad; ox <= rad; ++ox) {
                        for (int oz = -rad; oz <= rad; ++oz) {
                            if (rad >= 2 && abs(ox) == rad && abs(oz) == rad) continue;
                            if (rad == 3 && (abs(ox) + abs(oz) > 4)) continue;
                            int bx = wx + ox, bz = wz + oz;
                            if (bx < baseX || bx >= baseX + kChunkSize || bz < baseZ || bz >= baseZ + kChunkSize) continue;
                            int lx = bx - baseX, lz = bz - baseZ;
                            if (ch.blocks[lx][by][lz] == BLK_AIR) {
                                ch.blocks[lx][by][lz] = BLK_LEAVES;
                            }
                        }
                    }
                }
            } else {
                // Roble frondoso clásico
                for (int dy = -2; dy <= 2; ++dy) {
                    int rad = (dy == 2) ? 1 : 2;
                    int by = topY + dy;
                    if (by < 1 || by >= kChunkHeight) continue;
                    for (int ox = -rad; ox <= rad; ++ox) {
                        for (int oz = -rad; oz <= rad; ++oz) {
                            if (rad == 2 && abs(ox) == 2 && abs(oz) == 2 && (dy != 0 || ((wx + wz + ox) & 1))) continue;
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
        case BLK_DIRT:      outCol = {0.46f, 0.31f, 0.19f}; outMat = 2.0f;  break;
        case BLK_STONE:     outCol = {0.50f, 0.52f, 0.56f}; outMat = 3.0f;  break;
        case BLK_WOOD:      outCol = {0.36f, 0.23f, 0.13f}; outMat = 4.0f;  break;
        case BLK_LEAVES:    outCol = {0.21f, 0.44f, 0.17f}; outMat = 5.0f;  break;
        case BLK_SAND:      outCol = {0.84f, 0.77f, 0.56f}; outMat = 6.0f;  break;
        case BLK_SNOW:      outCol = {0.93f, 0.96f, 1.00f}; outMat = 7.0f;  break;
        case BLK_GOLD:      outCol = {0.98f, 0.78f, 0.22f}; outMat = 8.0f;  break;
        case BLK_GLOWSTONE: outCol = {1.00f, 0.80f, 0.42f}; outMat = 13.0f; break;
        case BLK_PLANKS:    outCol = {0.64f, 0.44f, 0.25f}; outMat = 14.0f; break;
        default:            outCol = {1.0f, 1.0f, 1.0f};    outMat = 3.0f;  break;
    }
}

float ComputeVertexAO(int wx, int wy, int wz, int face, int vIdx) {
    static const int dx[6] = { 0,  0,  0,  0,  1, -1};
    static const int dy[6] = { 0,  0,  1, -1,  0,  0};
    static const int dz[6] = { 1, -1,  0,  0,  0,  0};
    static const int corner[6][4][3] = {
        { {-1,-1, 0}, { 1,-1, 0}, { 1, 1, 0}, {-1, 1, 0} }, // +Z
        { { 1,-1, 0}, {-1,-1, 0}, {-1, 1, 0}, { 1, 1, 0} }, // -Z
        { {-1, 0, 1}, { 1, 0, 1}, { 1, 0,-1}, {-1, 0,-1} }, // +Y
        { {-1, 0,-1}, { 1, 0,-1}, { 1, 0, 1}, {-1, 0, 1} }, // -Y
        { { 0,-1, 1}, { 0,-1,-1}, { 0, 1,-1}, { 0, 1, 1} }, // +X
        { { 0,-1,-1}, { 0,-1, 1}, { 0, 1, 1}, { 0, 1,-1} }, // -X
    };
    const int ax = wx + dx[face], ay = wy + dy[face], az = wz + dz[face];
    const int cx = corner[face][vIdx][0], cy = corner[face][vIdx][1], cz = corner[face][vIdx][2];

    bool s1 = false, s2 = false;
    if (dx[face] != 0) {
        s1 = IsOpaqueBlock(GetWorldBlock(ax, ay + cy, az));
        s2 = IsOpaqueBlock(GetWorldBlock(ax, ay, az + cz));
    } else if (dy[face] != 0) {
        s1 = IsOpaqueBlock(GetWorldBlock(ax + cx, ay, az));
        s2 = IsOpaqueBlock(GetWorldBlock(ax, ay, az + cz));
    } else {
        s1 = IsOpaqueBlock(GetWorldBlock(ax + cx, ay, az));
        s2 = IsOpaqueBlock(GetWorldBlock(ax, ay + cy, az));
    }
    bool c = IsOpaqueBlock(GetWorldBlock(ax + cx, ay + cy, az + cz));
    int occ = (s1 && s2) ? 3 : (static_cast<int>(s1) + static_cast<int>(s2) + static_cast<int>(c));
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

                // Vegetación densa en estrella (pasto alto tupido y flores)
                if (blk == BLK_TALLGRASS || blk == BLK_FLOWER_WHITE || blk == BLK_FLOWER_RED) {
                    float mat = (blk == BLK_TALLGRASS) ? 9.0f : ((blk == BLK_FLOWER_WHITE) ? 10.0f : 11.0f);
                    uint32_t gh = Hash2D(wx, wz, g_WorldSeed + 8821u);
                    float tuftH = (blk == BLK_TALLGRASS) ? (0.72f + (gh % 45u) * 0.01f) : 0.85f;
                    float jx = ((gh >> 8) % 100u) * 0.0022f - 0.11f;
                    float jz = ((gh >> 16) % 100u) * 0.0022f - 0.11f;
                    auto addCrossPlane = [&](Vec3 a, Vec3 b) {
                        UINT bv = static_cast<UINT>(sVerts.size());
                        sVerts.push_back({ {wx + a.x + jx, (float)y,          wz + a.z + jz}, {0,1,0}, {1,1,1,0.72f}, {0,1}, mat });
                        sVerts.push_back({ {wx + b.x + jx, (float)y,          wz + b.z + jz}, {0,1,0}, {1,1,1,0.72f}, {1,1}, mat });
                        sVerts.push_back({ {wx + b.x + jx, (float)y + tuftH,  wz + b.z + jz}, {0,1,0}, {1,1,1,1.00f}, {1,0}, mat });
                        sVerts.push_back({ {wx + a.x + jx, (float)y + tuftH,  wz + a.z + jz}, {0,1,0}, {1,1,1,1.00f}, {0,0}, mat });
                        sIdx.push_back(bv+0); sIdx.push_back(bv+1); sIdx.push_back(bv+2);
                        sIdx.push_back(bv+0); sIdx.push_back(bv+2); sIdx.push_back(bv+3);
                        sIdx.push_back(bv+0); sIdx.push_back(bv+2); sIdx.push_back(bv+1);
                        sIdx.push_back(bv+0); sIdx.push_back(bv+3); sIdx.push_back(bv+2);
                    };
                    addCrossPlane({0.08f, 0, 0.08f}, {0.92f, 0, 0.92f});
                    addCrossPlane({0.92f, 0, 0.08f}, {0.08f, 0, 0.92f});
                    if (blk == BLK_TALLGRASS) {
                        addCrossPlane({0.06f, 0, 0.50f}, {0.94f, 0, 0.50f});
                    }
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
                    float aoVals[4]{};
                    for (int v = 0; v < 4; ++v) {
                        aoVals[v] = ComputeVertexAO(wx, y, wz, f, v);
                        sVerts.push_back({
                            { wx + fv[f][v].x, y + fv[f][v].y, wz + fv[f][v].z },
                            normals[f],
                            { col.x, col.y, col.z, aoVals[v] },
                            fuv[v],
                            mat
                        });
                    }
                    if (aoVals[0] + aoVals[2] > aoVals[1] + aoVals[3]) {
                        sIdx.push_back(bv+0); sIdx.push_back(bv+1); sIdx.push_back(bv+2);
                        sIdx.push_back(bv+0); sIdx.push_back(bv+2); sIdx.push_back(bv+3);
                    } else {
                        sIdx.push_back(bv+1); sIdx.push_back(bv+2); sIdx.push_back(bv+3);
                        sIdx.push_back(bv+1); sIdx.push_back(bv+3); sIdx.push_back(bv+0);
                    }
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
// Horizonte Multi-LOD estilo Distant Horizons (hasta 64 chunks)
// ============================================================
struct DistantSector {
    int sx = 0, sz = 0, lod = 1;
    ID3D11Buffer* solidVB = nullptr;
    ID3D11Buffer* solidIB = nullptr;
    UINT solidIndexCount  = 0;
    ID3D11Buffer* waterVB = nullptr;
    ID3D11Buffer* waterIB = nullptr;
    UINT waterIndexCount  = 0;

    ~DistantSector() {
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

std::unordered_map<int64_t, std::unique_ptr<DistantSector>> g_LodSectors;

inline int64_t PackLodKey(int lod, int sx, int sz) {
    uint64_t ux = static_cast<uint32_t>(sx) & 0xFFFFFFu;
    uint64_t uz = static_cast<uint32_t>(sz) & 0xFFFFFFu;
    uint64_t ul = static_cast<uint64_t>(lod & 0xFu);
    return static_cast<int64_t>((ul << 48) | (ux << 24) | uz);
}

void BuildDistantSectorMesh(DistantSector& sec) {
    sec.ReleaseBuffers();

    const int step  = (sec.lod == 1) ? 4 : ((sec.lod == 2) ? 8 : 16);
    const int cells = 16;
    const int span  = cells * step;
    const int baseX = sec.sx * span;
    const int baseZ = sec.sz * span;

    int   hGrid[18][18]{};
    bool  treeGrid[18][18]{};

    for (int gz = -1; gz <= cells; ++gz) {
        for (int gx = -1; gx <= cells; ++gx) {
            int wx = baseX + gx * step + step / 2;
            int wz = baseZ + gz * step + step / 2;
            int h  = ComputeTerrainHeight(wx, wz);
            float forest = Fbm2D(wx * 0.016f, wz * 0.016f, g_WorldSeed + 777u, 2);
            uint32_t ch  = Hash2D(baseX + gx * step, baseZ + gz * step, g_WorldSeed + 9001u);
            bool hasCanopy = (h > kWaterLevel + 1 && h < 35 && ((forest > 0.46f && (ch % 3u) != 0u) || (ch % 7u) == 0u));
            treeGrid[gx + 1][gz + 1] = hasCanopy;
            hGrid[gx + 1][gz + 1]    = hasCanopy ? std::min(kChunkHeight - 4, h + 3) : h;
        }
    }

    std::vector<VoxelVertex> sVerts, wVerts;
    std::vector<UINT> sIdx, wIdx;
    sVerts.reserve(2560);
    sIdx.reserve(3840);

    const float uvTile = static_cast<float>(step);

    for (int lx = 0; lx < cells; ++lx) {
        for (int lz = 0; lz < cells; ++lz) {
            int gx = lx + 1, gz = lz + 1;
            int h = hGrid[gx][gz];
            int wx = baseX + lx * step;
            int wz = baseZ + lz * step;
            float x0 = static_cast<float>(wx),       x1 = static_cast<float>(wx + step);
            float z0 = static_cast<float>(wz),       z1 = static_cast<float>(wz + step);
            float topY = static_cast<float>(h + 1);

            int slopeX = abs(hGrid[gx + 1][gz] - hGrid[gx - 1][gz]);
            int slopeZ = abs(hGrid[gx][gz + 1] - hGrid[gx][gz - 1]);
            int slope  = std::max(slopeX, slopeZ) / std::max(1, step / 2);

            bool canopy = treeGrid[gx][gz];
            float coldN = Fbm2D(wx * 0.0085f + 11.3f, wz * 0.0085f + 5.7f, g_WorldSeed + 6131u, 2);
            bool snowyBiome = (coldN < 0.35f);
            float topMat = 0.0f;
            float topAO  = canopy ? 0.78f : 1.0f;

            if (h <= kWaterLevel) {
                topMat = 6.0f; // Arena submarina / orilla
                UINT wb = static_cast<UINT>(wVerts.size());
                wVerts.push_back({ {x0, kWaterY, z1}, {0,1,0}, {1,1,1,1}, {0,      uvTile}, 0 });
                wVerts.push_back({ {x1, kWaterY, z1}, {0,1,0}, {1,1,1,1}, {uvTile, uvTile}, 0 });
                wVerts.push_back({ {x1, kWaterY, z0}, {0,1,0}, {1,1,1,1}, {uvTile, 0},      0 });
                wVerts.push_back({ {x0, kWaterY, z0}, {0,1,0}, {1,1,1,1}, {0,      0},      0 });
                wIdx.push_back(wb + 0); wIdx.push_back(wb + 1); wIdx.push_back(wb + 2);
                wIdx.push_back(wb + 0); wIdx.push_back(wb + 2); wIdx.push_back(wb + 3);
            } else if ((!canopy && h >= 40) || (snowyBiome && !canopy && slope < 3)) {
                topMat = (slope >= 3) ? 3.0f : 7.0f;
            } else if (snowyBiome && canopy) {
                topMat = 7.0f; // Copas de pinos nevados en bioma frío
                topAO  = 0.86f;
            } else if (!canopy && h >= 34 && slope >= 2) {
                topMat = 3.0f;
            } else {
                topMat = 0.0f; // Césped o copa verde de bosque distante (sin agujeros alfa)
            }

            // Cara superior de celda LOD
            UINT bv = static_cast<UINT>(sVerts.size());
            sVerts.push_back({ {x0, topY, z1}, {0,1,0}, {1,1,1,topAO}, {0,      uvTile}, topMat });
            sVerts.push_back({ {x1, topY, z1}, {0,1,0}, {1,1,1,topAO}, {uvTile, uvTile}, topMat });
            sVerts.push_back({ {x1, topY, z0}, {0,1,0}, {1,1,1,topAO}, {uvTile, 0},      topMat });
            sVerts.push_back({ {x0, topY, z0}, {0,1,0}, {1,1,1,topAO}, {0,      0},      topMat });
            sIdx.push_back(bv + 0); sIdx.push_back(bv + 1); sIdx.push_back(bv + 2);
            sIdx.push_back(bv + 0); sIdx.push_back(bv + 2); sIdx.push_back(bv + 3);

            // Faldas verticales contra vecinos más bajos (y bordes de sector para evitar rendijas entre LODs)
            struct SideSpec { int nx, nz; Vec3 norm; Vec3 p0, p1; bool border; };
            const SideSpec sides[4] = {
                {  0,  1, { 0, 0, 1}, {x0, 0, z1}, {x1, 0, z1}, (lz == cells - 1) }, // +Z
                {  0, -1, { 0, 0,-1}, {x1, 0, z0}, {x0, 0, z0}, (lz == 0) },         // -Z
                {  1,  0, { 1, 0, 0}, {x1, 0, z1}, {x1, 0, z0}, (lx == cells - 1) }, // +X
                { -1,  0, {-1, 0, 0}, {x0, 0, z0}, {x0, 0, z1}, (lx == 0) },         // -X
            };

            for (int sd = 0; sd < 4; ++sd) {
                const SideSpec& sp = sides[sd];
                int nH = hGrid[gx + sp.nx][gz + sp.nz];
                int botH = sp.border ? std::max(0, std::min(nH, h - 4)) : nH;
                if (h <= botH) continue;

                float botY = static_cast<float>(botH + 1);
                if (sp.border) botY = static_cast<float>(botH);
                float hDiff = std::max(1.0f, topY - botY);
                float sideMat = canopy ? 0.0f : ((h >= 34 || (h - botH) >= 4) ? 3.0f : 1.0f);
                float sideAO  = canopy ? 0.72f : 0.90f;

                UINT sb = static_cast<UINT>(sVerts.size());
                sVerts.push_back({ {sp.p0.x, botY, sp.p0.z}, sp.norm, {1,1,1,sideAO * 0.85f}, {0,      hDiff}, sideMat });
                sVerts.push_back({ {sp.p1.x, botY, sp.p1.z}, sp.norm, {1,1,1,sideAO * 0.85f}, {uvTile, hDiff}, sideMat });
                sVerts.push_back({ {sp.p1.x, topY, sp.p1.z}, sp.norm, {1,1,1,sideAO},         {uvTile, 0},     sideMat });
                sVerts.push_back({ {sp.p0.x, topY, sp.p0.z}, sp.norm, {1,1,1,sideAO},         {0,      0},     sideMat });
                sIdx.push_back(sb + 0); sIdx.push_back(sb + 1); sIdx.push_back(sb + 2);
                sIdx.push_back(sb + 0); sIdx.push_back(sb + 2); sIdx.push_back(sb + 3);
            }
        }
    }

    if (!sIdx.empty()) {
        sec.solidIndexCount = static_cast<UINT>(sIdx.size());
        D3D11_BUFFER_DESC vbd{};
        vbd.ByteWidth = static_cast<UINT>(sVerts.size() * sizeof(VoxelVertex));
        vbd.Usage     = D3D11_USAGE_DEFAULT;
        vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA vsd{};
        vsd.pSysMem = sVerts.data();
        g_pd3dDevice->CreateBuffer(&vbd, &vsd, &sec.solidVB);

        D3D11_BUFFER_DESC ibd{};
        ibd.ByteWidth = static_cast<UINT>(sIdx.size() * sizeof(UINT));
        ibd.Usage     = D3D11_USAGE_DEFAULT;
        ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA isd{};
        isd.pSysMem = sIdx.data();
        g_pd3dDevice->CreateBuffer(&ibd, &isd, &sec.solidIB);
    }

    if (!wIdx.empty()) {
        sec.waterIndexCount = static_cast<UINT>(wIdx.size());
        D3D11_BUFFER_DESC vbd{};
        vbd.ByteWidth = static_cast<UINT>(wVerts.size() * sizeof(VoxelVertex));
        vbd.Usage     = D3D11_USAGE_DEFAULT;
        vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA vsd{};
        vsd.pSysMem = wVerts.data();
        g_pd3dDevice->CreateBuffer(&vbd, &vsd, &sec.waterVB);

        D3D11_BUFFER_DESC ibd{};
        ibd.ByteWidth = static_cast<UINT>(wIdx.size() * sizeof(UINT));
        ibd.Usage     = D3D11_USAGE_DEFAULT;
        ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA isd{};
        isd.pSysMem = wIdx.data();
        g_pd3dDevice->CreateBuffer(&ibd, &isd, &sec.waterIB);
    }
}

void UpdateDistantSectors(const Vec3& playerPos, int renderDist, int detailDist, bool immediate) {
    if (renderDist <= detailDist) {
        g_LodSectors.clear();
        return;
    }

    const int ringMinC[4] = { 0, 0, 18, 36 };
    const int ringMaxC[4] = { 0, std::min(renderDist, 18), std::min(renderDist, 36), renderDist };

    int sRadPerLod[4]{};
    int psxPerLod[4]{};
    int pszPerLod[4]{};
    bool lodActive[4]{};

    for (int lod = 1; lod <= 3; ++lod) {
        if (ringMaxC[lod] <= ringMinC[lod]) continue;
        int span = (lod == 1 ? 4 : (lod == 2 ? 8 : 16)) * 16;
        lodActive[lod]  = true;
        psxPerLod[lod]  = FloorDiv(static_cast<int>(floorf(playerPos.x)), span);
        pszPerLod[lod]  = FloorDiv(static_cast<int>(floorf(playerPos.z)), span);
        sRadPerLod[lod] = (ringMaxC[lod] * 16 + span - 1) / span + 1;
    }

    for (auto it = g_LodSectors.begin(); it != g_LodSectors.end(); ) {
        int lod = it->second->lod;
        if (lod < 1 || lod > 3 || !lodActive[lod] ||
            abs(it->second->sx - psxPerLod[lod]) > sRadPerLod[lod] + 1 ||
            abs(it->second->sz - pszPerLod[lod]) > sRadPerLod[lod] + 1) {
            it = g_LodSectors.erase(it);
        } else {
            ++it;
        }
    }

    int genBudget = immediate ? 48 : 8;
    for (int lod = 1; lod <= 3 && genBudget > 0; ++lod) {
        if (!lodActive[lod]) continue;
        int step = (lod == 1) ? 4 : ((lod == 2) ? 8 : 16);
        int span = step * 16;
        int psx = psxPerLod[lod], psz = pszPerLod[lod], sRad = sRadPerLod[lod];
        int pcx = FloorDiv(static_cast<int>(floorf(playerPos.x)), kChunkSize);
        int pcz = FloorDiv(static_cast<int>(floorf(playerPos.z)), kChunkSize);
        float innerHalf = static_cast<float>(ringMinC[lod]) * 16.0f;
        float pWorldMinX = pcx * 16.0f - innerHalf;
        float pWorldMaxX = (pcx + 1) * 16.0f + innerHalf;
        float pWorldMinZ = pcz * 16.0f - innerHalf;
        float pWorldMaxZ = (pcz + 1) * 16.0f + innerHalf;

        for (int r = 0; r <= sRad && genBudget > 0; ++r) {
            for (int dx = -r; dx <= r && genBudget > 0; ++dx) {
                for (int dz = -r; dz <= r && genBudget > 0; ++dz) {
                    if (abs(dx) != r && abs(dz) != r) continue;
                    int sx = psx + dx, sz = psz + dz;
                    float sMinX = static_cast<float>(sx * span), sMaxX = static_cast<float>((sx + 1) * span);
                    float sMinZ = static_cast<float>(sz * span), sMaxZ = static_cast<float>((sz + 1) * span);
                    if (sMinX >= pWorldMinX && sMaxX <= pWorldMaxX && sMinZ >= pWorldMinZ && sMaxZ <= pWorldMaxZ) continue;

                    int64_t key = PackLodKey(lod, sx, sz);
                    if (g_LodSectors.find(key) == g_LodSectors.end()) {
                        auto sec = std::make_unique<DistantSector>();
                        sec->sx = sx;
                        sec->sz = sz;
                        sec->lod = lod;
                        BuildDistantSectorMesh(*sec);
                        g_LodSectors[key] = std::move(sec);
                        --genBudget;
                    }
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
    const Vec3& col,
    float matId = 12.0f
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
            verts.push_back({ xform(lp), n, {col.x, col.y, col.z, 1.0f}, {0.5f, 0.5f}, matId });
        }
        indices.push_back(bv+0); indices.push_back(bv+1); indices.push_back(bv+2);
        indices.push_back(bv+0); indices.push_back(bv+2); indices.push_back(bv+3);
    }
}

UINT UploadAnimalsMesh(const Vec3& playerPos, float timeSec, float nightFactor) {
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

    // Luciérnagas luminosas flotantes durante atardecer y noche
    if (nightFactor > 0.15f) {
        int baseX = static_cast<int>(floorf(playerPos.x));
        int baseZ = static_cast<int>(floorf(playerPos.z));
        for (int k = 0; k < 18; ++k) {
            float fk = static_cast<float>(k);
            float fx = static_cast<float>(baseX) + sinf(fk * 2.13f) * 18.0f + cosf(timeSec * 0.8f + fk) * 1.4f;
            float fz = static_cast<float>(baseZ) + cosf(fk * 1.71f) * 18.0f + sinf(timeSec * 0.7f + fk) * 1.4f;
            int surf = GetSurfaceHeightLoaded(static_cast<int>(floorf(fx)), static_cast<int>(floorf(fz)));
            if (surf >= kWaterLevel) {
                float fy = static_cast<float>(surf) + 1.5f + sinf(timeSec * 1.9f + fk * 1.7f) * 0.45f;
                AppendAnimalBox(verts, indices, {fx, fy, fz}, timeSec + fk, 0.0f, {0, 0, 0}, {0.055f, 0.055f, 0.055f}, {0.8f, 1.0f, 0.35f}, 15.0f);
            }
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
// Registro diagnóstico simple (minecraft.log)
// ============================================================
FILE* g_mcLogFile = nullptr;
std::chrono::steady_clock::time_point g_mcStart = std::chrono::steady_clock::now();

void McLog(const char* fmt, ...) {
    if (!g_mcLogFile) return;
    long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - g_mcStart).count();
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    fprintf(g_mcLogFile, "[+%lldms] %s\n", ms, buf);
    fflush(g_mcLogFile);
}

// ============================================================
// DirectX 11 Setup
// ============================================================
void RebuildShadowMap(int size) {
    if (g_shadowSRV) { g_shadowSRV->Release(); g_shadowSRV = nullptr; }
    if (g_shadowDSV) { g_shadowDSV->Release(); g_shadowDSV = nullptr; }
    if (g_shadowTex) { g_shadowTex->Release(); g_shadowTex = nullptr; }
    g_shadowSize = std::clamp(size, 512, 4096);

    D3D11_TEXTURE2D_DESC sd{};
    sd.Width            = static_cast<UINT>(g_shadowSize);
    sd.Height           = static_cast<UINT>(g_shadowSize);
    sd.MipLevels        = 1;
    sd.ArraySize        = 1;
    sd.Format           = DXGI_FORMAT_R32_TYPELESS;
    sd.SampleDesc.Count = 1;
    sd.Usage            = D3D11_USAGE_DEFAULT;
    sd.BindFlags        = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    if (SUCCEEDED(g_pd3dDevice->CreateTexture2D(&sd, nullptr, &g_shadowTex)) && g_shadowTex) {
        D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
        dsvDesc.Format        = DXGI_FORMAT_D32_FLOAT;
        dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        g_pd3dDevice->CreateDepthStencilView(g_shadowTex, &dsvDesc, &g_shadowDSV);

        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format              = DXGI_FORMAT_R32_FLOAT;
        srvDesc.ViewDimension       = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = 1;
        g_pd3dDevice->CreateShaderResourceView(g_shadowTex, &srvDesc, &g_shadowSRV);
    }
    McLog("ShadowMap created: %dx%d", g_shadowSize, g_shadowSize);
}

void CreateBloomRT(UINT w, UINT h, ID3D11Texture2D*& tex, ID3D11RenderTargetView*& rtv, ID3D11ShaderResourceView*& srv) {
    D3D11_TEXTURE2D_DESC d{};
    d.Width            = w;
    d.Height           = h;
    d.MipLevels        = 1;
    d.ArraySize        = 1;
    d.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
    d.SampleDesc.Count = 1;
    d.Usage            = D3D11_USAGE_DEFAULT;
    d.BindFlags        = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (SUCCEEDED(g_pd3dDevice->CreateTexture2D(&d, nullptr, &tex)) && tex) {
        g_pd3dDevice->CreateRenderTargetView(tex, nullptr, &rtv);
        g_pd3dDevice->CreateShaderResourceView(tex, nullptr, &srv);
    }
}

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

    hdrDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (SUCCEEDED(g_pd3dDevice->CreateTexture2D(&hdrDesc, nullptr, &g_sceneCopyTex)) && g_sceneCopyTex) {
        g_pd3dDevice->CreateShaderResourceView(g_sceneCopyTex, nullptr, &g_sceneCopySRV);
    }

    D3D11_TEXTURE2D_DESC depthDesc{};
    depthDesc.Width            = width;
    depthDesc.Height           = height;
    depthDesc.MipLevels        = 1;
    depthDesc.ArraySize        = 1;
    depthDesc.Format           = DXGI_FORMAT_R24G8_TYPELESS;
    depthDesc.SampleDesc.Count = 1;
    depthDesc.Usage            = D3D11_USAGE_DEFAULT;
    depthDesc.BindFlags        = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    if (SUCCEEDED(g_pd3dDevice->CreateTexture2D(&depthDesc, nullptr, &g_depthStencilBuffer)) && g_depthStencilBuffer) {
        D3D11_DEPTH_STENCIL_VIEW_DESC dsvW{};
        dsvW.Format        = DXGI_FORMAT_D24_UNORM_S8_UINT;
        dsvW.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        g_pd3dDevice->CreateDepthStencilView(g_depthStencilBuffer, &dsvW, &g_depthStencilView);

        D3D11_DEPTH_STENCIL_VIEW_DESC dsvRo{};
        dsvRo.Format        = DXGI_FORMAT_D24_UNORM_S8_UINT;
        dsvRo.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        dsvRo.Flags         = D3D11_DSV_READ_ONLY_DEPTH | D3D11_DSV_READ_ONLY_STENCIL;
        g_pd3dDevice->CreateDepthStencilView(g_depthStencilBuffer, &dsvRo, &g_depthReadOnlyDSV);

        D3D11_SHADER_RESOURCE_VIEW_DESC depthSrvDesc{};
        depthSrvDesc.Format              = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
        depthSrvDesc.ViewDimension       = D3D11_SRV_DIMENSION_TEXTURE2D;
        depthSrvDesc.Texture2D.MipLevels = 1;
        g_pd3dDevice->CreateShaderResourceView(g_depthStencilBuffer, &depthSrvDesc, &g_depthSRV);
    }

    UINT bw = std::max<UINT>(1, width / 4);
    UINT bh = std::max<UINT>(1, height / 4);
    CreateBloomRT(bw, bh, g_bloomBrightTex, g_bloomBrightRTV, g_bloomBrightSRV);
    CreateBloomRT(bw, bh, g_bloomPingTex,   g_bloomPingRTV,   g_bloomPingSRV);
    CreateBloomRT(bw, bh, g_bloomPongTex,   g_bloomPongRTV,   g_bloomPongSRV);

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
    if (g_bloomPongSRV)         { g_bloomPongSRV->Release();         g_bloomPongSRV = nullptr; }
    if (g_bloomPongRTV)         { g_bloomPongRTV->Release();         g_bloomPongRTV = nullptr; }
    if (g_bloomPongTex)         { g_bloomPongTex->Release();         g_bloomPongTex = nullptr; }
    if (g_bloomPingSRV)         { g_bloomPingSRV->Release();         g_bloomPingSRV = nullptr; }
    if (g_bloomPingRTV)         { g_bloomPingRTV->Release();         g_bloomPingRTV = nullptr; }
    if (g_bloomPingTex)         { g_bloomPingTex->Release();         g_bloomPingTex = nullptr; }
    if (g_bloomBrightSRV)       { g_bloomBrightSRV->Release();       g_bloomBrightSRV = nullptr; }
    if (g_bloomBrightRTV)       { g_bloomBrightRTV->Release();       g_bloomBrightRTV = nullptr; }
    if (g_bloomBrightTex)       { g_bloomBrightTex->Release();       g_bloomBrightTex = nullptr; }
    if (g_reflectDepthDSV)      { g_reflectDepthDSV->Release();      g_reflectDepthDSV = nullptr; }
    if (g_reflectDepthBuf)      { g_reflectDepthBuf->Release();      g_reflectDepthBuf = nullptr; }
    if (g_reflectSRV)           { g_reflectSRV->Release();           g_reflectSRV = nullptr; }
    if (g_reflectRTV)           { g_reflectRTV->Release();           g_reflectRTV = nullptr; }
    if (g_reflectTex)           { g_reflectTex->Release();           g_reflectTex = nullptr; }
    if (g_depthSRV)             { g_depthSRV->Release();             g_depthSRV = nullptr; }
    if (g_depthReadOnlyDSV)     { g_depthReadOnlyDSV->Release();     g_depthReadOnlyDSV = nullptr; }
    if (g_depthStencilView)     { g_depthStencilView->Release();     g_depthStencilView = nullptr; }
    if (g_depthStencilBuffer)   { g_depthStencilBuffer->Release();   g_depthStencilBuffer = nullptr; }
    if (g_sceneCopySRV)         { g_sceneCopySRV->Release();         g_sceneCopySRV = nullptr; }
    if (g_sceneCopyTex)         { g_sceneCopyTex->Release();         g_sceneCopyTex = nullptr; }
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
        McLog("ERROR shader %s (%s): %s", entry, target, msg);
        MessageBoxA(nullptr, msg, entry, MB_ICONERROR | MB_OK);
        if (err) err->Release();
        return false;
    }
    if (err) err->Release();
    return true;
}

bool InitPipeline() {
    ID3DBlob *vsV = nullptr, *vsSh = nullptr, *psSh = nullptr, *psV = nullptr, *psW = nullptr;
    ID3DBlob *vsWth = nullptr, *psWth = nullptr;
    ID3DBlob *vsS = nullptr, *vsSk = nullptr, *psSky = nullptr;
    ID3DBlob *psBb = nullptr, *psBh = nullptr, *psBv = nullptr, *psPost = nullptr;

    if (!CompileShader(kVoxelShaders, "VS",         "vs_4_0", &vsV))    return false;
    if (!CompileShader(kVoxelShaders, "VS_Shadow",  "vs_4_0", &vsSh))   return false;
    if (!CompileShader(kVoxelShaders, "PS_Shadow",  "ps_4_0", &psSh))   return false;
    if (!CompileShader(kVoxelShaders, "PS_Voxel",   "ps_4_0", &psV))    return false;
    if (!CompileShader(kVoxelShaders, "PS_Water",   "ps_4_0", &psW))    return false;
    if (!CompileShader(kVoxelShaders, "VS_Weather", "vs_4_0", &vsWth))  return false;
    if (!CompileShader(kVoxelShaders, "PS_Weather", "ps_4_0", &psWth))  return false;
    if (!CompileShader(kPostShaders,  "VS_Screen",  "vs_4_0", &vsS))    return false;
    if (!CompileShader(kPostShaders,  "VS_Sky",     "vs_4_0", &vsSk))   return false;
    if (!CompileShader(kPostShaders,  "PS_Sky",     "ps_4_0", &psSky))  return false;
    if (!CompileShader(kPostShaders,  "PS_BloomBright", "ps_4_0", &psBb))  return false;
    if (!CompileShader(kPostShaders,  "PS_BloomBlurH",  "ps_4_0", &psBh))  return false;
    if (!CompileShader(kPostShaders,  "PS_BloomBlurV",  "ps_4_0", &psBv))  return false;
    if (!CompileShader(kPostShaders,  "PS_Post",        "ps_4_0", &psPost))return false;

    g_pd3dDevice->CreateVertexShader(vsV->GetBufferPointer(),    vsV->GetBufferSize(),    nullptr, &g_vsVoxel);
    g_pd3dDevice->CreateVertexShader(vsSh->GetBufferPointer(),   vsSh->GetBufferSize(),   nullptr, &g_vsShadow);
    g_pd3dDevice->CreatePixelShader(psSh->GetBufferPointer(),    psSh->GetBufferSize(),   nullptr, &g_psShadow);
    g_pd3dDevice->CreatePixelShader(psV->GetBufferPointer(),     psV->GetBufferSize(),    nullptr, &g_psVoxel);
    g_pd3dDevice->CreatePixelShader(psW->GetBufferPointer(),     psW->GetBufferSize(),    nullptr, &g_psWater);
    g_pd3dDevice->CreateVertexShader(vsWth->GetBufferPointer(),  vsWth->GetBufferSize(),  nullptr, &g_vsWeather);
    g_pd3dDevice->CreatePixelShader(psWth->GetBufferPointer(),   psWth->GetBufferSize(),  nullptr, &g_psWeather);
    g_pd3dDevice->CreateVertexShader(vsS->GetBufferPointer(),    vsS->GetBufferSize(),    nullptr, &g_vsScreen);
    g_pd3dDevice->CreateVertexShader(vsSk->GetBufferPointer(),   vsSk->GetBufferSize(),   nullptr, &g_vsSky);
    g_pd3dDevice->CreatePixelShader(psSky->GetBufferPointer(),   psSky->GetBufferSize(),  nullptr, &g_psSky);
    g_pd3dDevice->CreatePixelShader(psBb->GetBufferPointer(),    psBb->GetBufferSize(),   nullptr, &g_psBloomBright);
    g_pd3dDevice->CreatePixelShader(psBh->GetBufferPointer(),    psBh->GetBufferSize(),   nullptr, &g_psBloomBlurH);
    g_pd3dDevice->CreatePixelShader(psBv->GetBufferPointer(),    psBv->GetBufferSize(),   nullptr, &g_psBloomBlurV);
    g_pd3dDevice->CreatePixelShader(psPost->GetBufferPointer(),  psPost->GetBufferSize(), nullptr, &g_psPost);

    D3D11_INPUT_ELEMENT_DESC layout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT,          0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    g_pd3dDevice->CreateInputLayout(layout, 5, vsV->GetBufferPointer(), vsV->GetBufferSize(), &g_inputLayout);

    vsV->Release(); vsSh->Release(); psSh->Release(); psV->Release(); psW->Release(); vsWth->Release(); psWth->Release();
    vsS->Release(); vsSk->Release(); psSky->Release(); psBb->Release(); psBh->Release(); psBv->Release(); psPost->Release();
    McLog("All 14 BSL-style HLSL shaders compiled cleanly.");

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

    D3D11_DEPTH_STENCIL_DESC dsdLe{};
    dsdLe.DepthEnable    = TRUE;
    dsdLe.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dsdLe.DepthFunc      = D3D11_COMPARISON_LESS_EQUAL;
    g_pd3dDevice->CreateDepthStencilState(&dsdLe, &g_depthLessEqualReadOnly);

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

    D3D11_RASTERIZER_DESC rsh{};
    rsh.FillMode        = D3D11_FILL_SOLID;
    rsh.CullMode        = D3D11_CULL_NONE;
    rsh.DepthBias       = 55;
    rsh.SlopeScaledDepthBias = 1.6f;
    rsh.DepthClipEnable = TRUE;
    g_pd3dDevice->CreateRasterizerState(&rsh, &g_rasterShadow);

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

    D3D11_SAMPLER_DESC psd = sd;
    psd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    g_pd3dDevice->CreateSamplerState(&psd, &g_samplerPoint);

    D3D11_SAMPLER_DESC csd{};
    csd.Filter         = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    csd.AddressU       = D3D11_TEXTURE_ADDRESS_BORDER;
    csd.AddressV       = D3D11_TEXTURE_ADDRESS_BORDER;
    csd.AddressW       = D3D11_TEXTURE_ADDRESS_BORDER;
    csd.BorderColor[0] = 1.0f; csd.BorderColor[1] = 1.0f; csd.BorderColor[2] = 1.0f; csd.BorderColor[3] = 1.0f;
    csd.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    csd.MaxLOD         = D3D11_FLOAT32_MAX;
    g_pd3dDevice->CreateSamplerState(&csd, &g_samplerShadowCmp);

    D3D11_SAMPLER_DESC bsd{};
    bsd.Filter         = D3D11_FILTER_ANISOTROPIC;
    bsd.AddressU       = D3D11_TEXTURE_ADDRESS_WRAP;
    bsd.AddressV       = D3D11_TEXTURE_ADDRESS_WRAP;
    bsd.AddressW       = D3D11_TEXTURE_ADDRESS_WRAP;
    bsd.MaxAnisotropy  = 8;
    bsd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    bsd.MaxLOD         = D3D11_FLOAT32_MAX;
    g_pd3dDevice->CreateSamplerState(&bsd, &g_samplerBlockWrap);

    // ============================================================
    // Generador Procedural de Texturas PBR Ultra-Nitidas 256x256 (Albedo + Normal/Rough/Height)
    // ============================================================
    {
        constexpr int kTexSize = 256;
        constexpr int kSlices  = 15;
        constexpr int kMips    = 9; // 256 -> 128 -> 64 -> 32 -> 16 -> 8 -> 4 -> 2 -> 1

        auto wrapHash = [](int x, int y, int period, uint32_t seed) -> float {
            int wx = ((x % period) + period) % period;
            int wy = ((y % period) + period) % period;
            uint32_t h = static_cast<uint32_t>(wx) * 374761393u + static_cast<uint32_t>(wy) * 668265263u + seed * 1442695041u;
            h = (h ^ (h >> 13)) * 1274126177u;
            return static_cast<float>((h ^ (h >> 16)) & 0xFFFFu) / 65535.0f;
        };
        auto tileNoise = [&](float u, float v, int period, uint32_t seed) -> float {
            float x = u * period;
            float y = v * period;
            int ix = static_cast<int>(floorf(x));
            int iy = static_cast<int>(floorf(y));
            float fx = x - ix;
            float fy = y - iy;
            fx = fx * fx * (3.0f - 2.0f * fx);
            fy = fy * fy * (3.0f - 2.0f * fy);
            float a = wrapHash(ix,     iy,     period, seed);
            float b = wrapHash(ix + 1, iy,     period, seed);
            float c = wrapHash(ix,     iy + 1, period, seed);
            float d = wrapHash(ix + 1, iy + 1, period, seed);
            return (a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fy;
        };
        auto tileFbm = [&](float u, float v, int basePeriod, int octaves, uint32_t seed) -> float {
            float sum = 0.0f, amp = 0.5f, norm = 0.0f;
            int p = basePeriod;
            for (int o = 0; o < octaves; ++o) {
                sum += tileNoise(u, v, p, seed + static_cast<uint32_t>(o) * 97u) * amp;
                norm += amp;
                amp *= 0.5f;
                p *= 2;
            }
            return sum / norm;
        };
        auto tileVoronoi = [&](float u, float v, int cells, uint32_t seed, float& outEdge, float& outId) {
            float x = u * cells;
            float y = v * cells;
            int ix = static_cast<int>(floorf(x));
            int iy = static_cast<int>(floorf(y));
            float min1 = 9.0f, min2 = 9.0f;
            float bestId = 0.0f;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    int cx = ix + dx;
                    int cy = iy + dy;
                    float jx = wrapHash(cx, cy, cells, seed + 11u);
                    float jy = wrapHash(cx, cy, cells, seed + 37u);
                    float px = (cx + 0.14f + jx * 0.72f) - x;
                    float py = (cy + 0.14f + jy * 0.72f) - y;
                    float dist = sqrtf(px * px + py * py);
                    if (dist < min1) {
                        min2 = min1;
                        min1 = dist;
                        bestId = wrapHash(cx, cy, cells, seed + 73u);
                    } else if (dist < min2) {
                        min2 = dist;
                    }
                }
            }
            outEdge = std::clamp((min2 - min1) * 1.45f, 0.0f, 1.0f);
            outId = bestId;
        };

        struct TexelPBR { float r, g, b, a, rough, height; };
        auto wrapCoord = [](int c) -> int {
            int r = c % kTexSize;
            return (r < 0) ? (r + kTexSize) : r;
        };
        auto stampLeaf = [&](std::vector<TexelPBR>& buf, float cx, float cy, float len, float wid, float angle,
                             float cr, float cg, float cb, float rough, float hBase) {
            float ca = cosf(angle), sa = sinf(angle);
            int rad = static_cast<int>(ceilf(std::max(len, wid))) + 2;
            for (int dy = -rad; dy <= rad; ++dy) {
                for (int dx = -rad; dx <= rad; ++dx) {
                    float lx = dx * ca + dy * sa;
                    float ly = -dx * sa + dy * ca;
                    float tx = lx / len;
                    if (tx < -1.0f || tx > 1.0f) continue;
                    float halfW = wid * powf(std::max(0.0f, 1.0f - tx * tx), 0.72f);
                    if (fabsf(ly) > halfW || halfW < 0.25f) continue;

                    float edgeT = 1.0f - fabsf(ly) / halfW;
                    float vein = expf(-fabsf(ly) * 1.1f) * 0.18f + expf(-fabsf(ly - lx * 0.35f) * 1.6f) * 0.08f;
                    float bevel = powf(std::clamp(edgeT * 1.45f, 0.0f, 1.0f), 0.45f);
                    float light = 0.78f + 0.28f * (-tx * 0.4f + bevel * 0.6f);

                    int px = wrapCoord(static_cast<int>(floorf(cx)) + dx);
                    int py = wrapCoord(static_cast<int>(floorf(cy)) + dy);
                    TexelPBR& dst = buf[py * kTexSize + px];
                    dst.r = std::clamp(cr * light - vein * 0.06f, 0.0f, 1.0f);
                    dst.g = std::clamp(cg * light - vein * 0.04f, 0.0f, 1.0f);
                    dst.b = std::clamp(cb * light - vein * 0.04f, 0.0f, 1.0f);
                    dst.a = 1.0f;
                    dst.rough = rough;
                    dst.height = std::clamp(hBase + bevel * 0.28f + vein * 0.15f, 0.0f, 1.0f);
                }
            }
        };
        auto stampBlade = [&](std::vector<TexelPBR>& buf, float bx, float by, float len, float wid, float curve, float angle,
                              float r0, float g0, float b0, float r1, float g1, float b1, float rough, float hPeak) {
            float ca = cosf(angle), sa = sinf(angle);
            int rad = static_cast<int>(ceilf(len + wid + fabsf(curve))) + 2;
            for (int dy = -rad; dy <= rad; ++dy) {
                for (int dx = -rad; dx <= rad; ++dx) {
                    float along = dx * ca + dy * sa;
                    float perp  = -dx * sa + dy * ca;
                    if (along < 0.0f || along > len) continue;
                    float u = along / len;
                    float centerOffset = curve * u * u;
                    float hw = wid * (1.0f - u * 0.90f);
                    float dp = fabsf(perp - centerOffset);
                    if (dp > hw) continue;

                    float ridge = 1.0f - dp / std::max(0.25f, hw);
                    int px = wrapCoord(static_cast<int>(floorf(bx)) + dx);
                    int py = wrapCoord(static_cast<int>(floorf(by)) + dy);
                    TexelPBR& dst = buf[py * kTexSize + px];
                    float shade = 0.84f + ridge * 0.24f;
                    dst.r = std::clamp((r0 + (r1 - r0) * u) * shade, 0.0f, 1.0f);
                    dst.g = std::clamp((g0 + (g1 - g0) * u) * shade, 0.0f, 1.0f);
                    dst.b = std::clamp((b0 + (b1 - b0) * u) * shade, 0.0f, 1.0f);
                    dst.a = 1.0f;
                    dst.rough = rough;
                    dst.height = std::max(dst.height, std::clamp(0.40f + u * hPeak + ridge * 0.14f, 0.0f, 1.0f));
                }
            }
        };

        std::vector<std::vector<uint8_t>> albMips(kSlices * kMips);
        std::vector<std::vector<uint8_t>> nhMips(kSlices * kMips);
        std::vector<D3D11_SUBRESOURCE_DATA> albInit(kSlices * kMips);
        std::vector<D3D11_SUBRESOURCE_DATA> nhInit(kSlices * kMips);

        std::vector<TexelPBR> base(kTexSize * kTexSize);
        auto toU8 = [](float v) -> uint8_t {
            return static_cast<uint8_t>(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f));
        };

        for (int s = 0; s < kSlices; ++s) {
            if (s >= 9 && s <= 12) {
                std::fill(base.begin(), base.end(), TexelPBR{0.5f, 0.5f, 0.5f, 1.0f, 0.80f, 0.5f});
            } else if (s == 5) {
                std::fill(base.begin(), base.end(), TexelPBR{0.08f, 0.22f, 0.06f, 0.0f, 0.68f, 0.12f});
                // Pequeñas ramitas internas en las hojas
                for (int tIdx = 0; tIdx < 12; ++tIdx) {
                    float cx = wrapHash(tIdx, 1, 64, 1501u) * kTexSize;
                    float cy = wrapHash(tIdx, 2, 64, 1501u) * kTexSize;
                    float ang = wrapHash(tIdx, 3, 64, 1501u) * 6.28318f;
                    stampBlade(base, cx, cy, 42.0f, 2.8f, 3.0f, ang,
                               0.20f, 0.13f, 0.07f, 0.24f, 0.16f, 0.09f, 0.85f, 0.25f);
                }
                // 260 hojas botánicas superpuestas con nervadura central y relieve
                for (int i = 0; i < 260; ++i) {
                    float cx = wrapHash(i, 11, 256, 1019u) * kTexSize;
                    float cy = wrapHash(i, 23, 256, 1021u) * kTexSize;
                    float len = 11.0f + wrapHash(i, 31, 256, 1031u) * 10.0f;
                    float wid = 5.5f + wrapHash(i, 37, 256, 1033u) * 4.5f;
                    float ang = wrapHash(i, 41, 256, 1039u) * 6.28318f;
                    float tone = wrapHash(i, 47, 256, 1049u);
                    float layer = static_cast<float>(i) / 260.0f;
                    float depthBoost = 0.55f + layer * 0.55f;
                    float r = (0.11f + tone * 0.12f) * depthBoost;
                    float g = (0.34f + tone * 0.20f) * depthBoost;
                    float b = (0.07f + tone * 0.08f) * depthBoost;
                    stampLeaf(base, cx, cy, len, wid, ang, r, g, b, 0.56f + (1.0f - layer) * 0.18f, 0.22f + layer * 0.45f);
                }
            } else {
                for (int y = 0; y < kTexSize; ++y) {
                    float v = (y + 0.5f) / kTexSize;
                    for (int x = 0; x < kTexSize; ++x) {
                        float u = (x + 0.5f) / kTexSize;
                        float n1 = tileFbm(u, v, 8, 4, 101u + s * 17u);
                        float n2 = tileFbm(u, v, 24, 3, 503u + s * 31u);
                        float micro = tileNoise(u, v, 128, 907u + s * 13u);

                        TexelPBR p{0.5f, 0.5f, 0.5f, 1.0f, 0.80f, 0.5f};

                        if (s == 0) {
                            float soil = tileFbm(u, v, 12, 3, 211u);
                            float clover = tileFbm(u, v, 6, 3, 331u);
                            float h = std::clamp(0.24f + soil * 0.35f + n2 * 0.25f + micro * 0.16f, 0.0f, 1.0f);
                            float tint = 0.82f + clover * 0.32f;
                            p.r = std::clamp(0.16f * tint * (0.72f + h * 0.45f), 0.0f, 1.0f);
                            p.g = std::clamp(0.42f * (0.76f + h * 0.42f), 0.0f, 1.0f);
                            p.b = std::clamp(0.11f * (0.72f + h * 0.38f), 0.0f, 1.0f);
                            p.rough = 0.82f - n2 * 0.14f;
                            p.height = h * 0.65f;
                        } else if (s == 1) {
                            float overhang = 0.21f + 0.12f * tileFbm(u, 0.25f, 8, 3, 409u) + 0.055f * sinf(u * 31.4159f);
                            if (v < overhang) {
                                float shade = std::clamp((overhang - v) / 0.045f, 0.0f, 1.0f);
                                p.r = 0.16f + n2 * 0.11f;
                                p.g = 0.44f + n2 * 0.18f;
                                p.b = 0.11f + n2 * 0.07f;
                                p.rough = 0.72f;
                                p.height = 0.74f + shade * 0.20f + micro * 0.06f;
                            } else {
                                float edgeShadow = std::clamp((v - overhang) * 14.0f, 0.48f, 1.0f);
                                float edge = 0.0f, pid = 0.0f;
                                tileVoronoi(u, v, 14, 701u, edge, pid);
                                float pebble = (pid > 0.78f) ? std::clamp((edge - 0.14f) * 1.5f, 0.0f, 1.0f) : 0.0f;
                                float h = std::clamp(n1 * 0.50f + n2 * 0.28f + micro * 0.12f + pebble * 0.28f, 0.0f, 1.0f);
                                p.r = (0.34f + h * 0.16f + pebble * 0.10f) * edgeShadow;
                                p.g = (0.22f + h * 0.11f + pebble * 0.09f) * edgeShadow;
                                p.b = (0.14f + h * 0.07f + pebble * 0.09f) * edgeShadow;
                                p.rough = 0.92f - pebble * 0.22f;
                                p.height = h * 0.62f;
                            }
                        } else if (s == 2) {
                            float edge = 0.0f, pid = 0.0f;
                            tileVoronoi(u, v, 12, 709u, edge, pid);
                            float crack = (fabsf(n2 - 0.50f) < 0.032f) ? 0.22f : 0.0f;
                            float pebble = (pid > 0.76f) ? std::clamp((edge - 0.12f) * 1.4f, 0.0f, 1.0f) : 0.0f;
                            float h = std::clamp(n1 * 0.48f + n2 * 0.28f + micro * 0.14f + pebble * 0.28f - crack, 0.02f, 1.0f);
                            p.r = 0.34f + h * 0.17f + pebble * 0.10f;
                            p.g = 0.22f + h * 0.11f + pebble * 0.09f;
                            p.b = 0.13f + h * 0.07f + pebble * 0.09f;
                            p.rough = 0.92f - pebble * 0.24f;
                            p.height = h;
                        } else if (s == 3) {
                            // Adoquín Voronoi HD deformado + fracturas minerales y mortero profundo
                            float uw = u + (n1 - 0.5f) * 0.055f;
                            float vw = v + (n2 - 0.5f) * 0.055f;
                            float edge = 0.0f, pid = 0.0f;
                            tileVoronoi(uw, vw, 7, 811u, edge, pid);
                            float bevel = powf(std::clamp(edge * 1.25f, 0.0f, 1.0f), 0.38f);
                            float mortar = std::clamp(1.0f - edge * 6.5f, 0.0f, 1.0f);
                            float rockGrain = tileFbm(u, v, 16, 4, 823u);
                            float veinCrack = (fabsf(rockGrain - 0.48f) < 0.022f) ? 0.18f : 0.0f;
                            float h = std::clamp(bevel * (0.74f + rockGrain * 0.24f - veinCrack) * (1.0f - mortar * 0.88f), 0.02f, 1.0f);
                            float tone = 0.38f + pid * 0.22f + rockGrain * 0.16f + micro * 0.06f;
                            float moss = (mortar > 0.28f && n1 > 0.58f) ? 0.45f : 0.0f;
                            p.r = tone * (1.0f - mortar * 0.62f) * (1.0f - moss * 0.38f);
                            p.g = (tone + 0.02f) * (1.0f - mortar * 0.58f) + moss * 0.14f;
                            p.b = (tone + 0.05f) * (1.0f - mortar * 0.54f) * (1.0f - moss * 0.32f);
                            p.rough = 0.58f + mortar * 0.34f + rockGrain * 0.14f;
                            p.height = h;
                        } else if (s == 4) {
                            // Corteza de árbol realista: placas verticales profundas + grietas horizontales + fibra
                            float warp = tileFbm(u, v, 5, 3, 911u) * 0.18f;
                            float sVal = fabsf(sinf((u + warp) * 3.14159265f * 9.0f));
                            float ridge = powf(sVal, 0.52f);
                            float crossSplit = tileFbm(u * 0.5f, v * 3.0f, 10, 3, 929u);
                            float horizCrack = (fabsf(crossSplit - 0.52f) < 0.040f) ? 0.30f : 0.0f;
                            float fiber = tileFbm(u * 2.5f, v * 0.5f, 24, 3, 919u);
                            float lichen = (micro > 0.90f && ridge > 0.72f) ? 0.12f : 0.0f;
                            float h = std::clamp(ridge * 0.62f + fiber * 0.32f + micro * 0.08f - horizCrack, 0.02f, 1.0f);
                            p.r = std::clamp(0.16f + h * 0.24f + lichen * 0.18f, 0.0f, 1.0f);
                            p.g = std::clamp(0.10f + h * 0.15f + lichen * 0.22f, 0.0f, 1.0f);
                            p.b = std::clamp(0.06f + h * 0.09f + lichen * 0.18f, 0.0f, 1.0f);
                            p.rough = 0.92f - h * 0.14f;
                            p.height = h;
                        } else if (s == 6) {
                            // Arena fina esculpida por viento + granos de concha/cuarzo
                            float warp = tileFbm(u, v, 4, 2, 1103u) * 0.20f;
                            float phase = (u + v * 0.45f + warp) * 6.2831853f * 6.0f;
                            float ripple = sinf(phase) * 0.5f + 0.5f;
                            ripple = powf(ripple, 0.75f);
                            float spec = (micro > 0.96f) ? 0.16f : 0.0f;
                            float darkSpeck = (micro < 0.04f) ? -0.10f : 0.0f;
                            float h = std::clamp(ripple * 0.54f + n2 * 0.28f + micro * 0.18f, 0.0f, 1.0f);
                            p.r = std::clamp(0.76f + h * 0.13f + spec + darkSpeck, 0.0f, 1.0f);
                            p.g = std::clamp(0.68f + h * 0.13f + spec + darkSpeck, 0.0f, 1.0f);
                            p.b = std::clamp(0.49f + h * 0.12f + spec + darkSpeck, 0.0f, 1.0f);
                            p.rough = (micro > 0.96f) ? 0.20f : (0.86f - ripple * 0.12f);
                            p.height = h;
                        } else if (s == 7) {
                            // Nieve fresca esculpida por el viento + microcristales brillantes
                            float warp = tileFbm(u, v, 4, 2, 1207u) * 0.15f;
                            float drift = sinf((u * 0.7f + v + warp) * 6.2831853f * 3.0f) * 0.5f + 0.5f;
                            float powder = n2 * 0.30f + micro * 0.18f;
                            float sparkle = (micro > 0.955f) ? 1.0f : 0.0f;
                            float h = std::clamp(drift * 0.55f + powder, 0.0f, 1.0f);
                            p.r = std::clamp(0.84f + h * 0.15f + sparkle * 0.05f, 0.0f, 1.0f);
                            p.g = std::clamp(0.89f + h * 0.10f + sparkle * 0.04f, 0.0f, 1.0f);
                            p.b = std::clamp(0.95f + h * 0.05f, 0.0f, 1.0f);
                            p.rough = (sparkle > 0.5f) ? 0.06f : (0.52f - drift * 0.12f);
                            p.height = h;
                        } else if (s == 8) {
                            // Oro macizo con doble bisel, remaches y cepillado diagonal
                            float bx = std::min(u, 1.0f - u);
                            float by = std::min(v, 1.0f - v);
                            float minB = std::min(bx, by);
                            float outerBevel = std::clamp((minB - 0.025f) * 18.0f, 0.0f, 1.0f);
                            float groove = (fabsf(minB - 0.12f) < 0.022f) ? 0.25f : 0.0f;
                            float brush = tileNoise(u * 0.5f + v * 0.5f, u - v, 64, 1289u) * 0.12f;
                            float rivet = 0.0f;
                            for (int rx = 0; rx < 2; ++rx) {
                                for (int ry = 0; ry < 2; ++ry) {
                                    float dxR = u - (rx ? 0.84f : 0.16f);
                                    float dyR = v - (ry ? 0.84f : 0.16f);
                                    float dR = sqrtf(dxR * dxR + dyR * dyR);
                                    if (dR < 0.032f) rivet = std::max(rivet, 1.0f - dR / 0.032f);
                                }
                            }
                            float h = std::clamp(0.28f + outerBevel * 0.55f - groove + brush * 0.35f + rivet * 0.25f, 0.0f, 1.0f);
                            p.r = std::clamp(0.84f + h * 0.16f, 0.0f, 1.0f);
                            p.g = std::clamp(0.64f + h * 0.20f, 0.0f, 1.0f);
                            p.b = std::clamp(0.16f + h * 0.12f, 0.0f, 1.0f);
                            p.rough = std::clamp(0.22f - outerBevel * 0.08f + groove * 0.25f, 0.08f, 0.9f);
                            p.height = h;
                        } else if (s == 13) {
                            // Farol ornamental: hierro forjado + filigrana cruzada sobre núcleo de cristal ámbar
                            float bx = fabsf(u - 0.5f), by = fabsf(v - 0.5f);
                            bool crossBars = (fabsf(u - v) < 0.042f || fabsf((u + v) - 1.0f) < 0.042f) && (bx > 0.12f || by > 0.12f);
                            bool rim = (bx > 0.38f || by > 0.38f);
                            if (rim || crossBars) {
                                p.r = 0.20f + n2 * 0.08f + micro * 0.04f;
                                p.g = 0.15f + n2 * 0.06f + micro * 0.03f;
                                p.b = 0.11f + n2 * 0.05f + micro * 0.03f;
                                p.a = 0.0f;
                                p.rough = 0.34f;
                                p.height = rim ? 0.94f : 0.78f;
                            } else {
                                float edge = 0.0f, pid = 0.0f;
                                tileVoronoi(u, v, 8, 1307u, edge, pid);
                                float glow = std::clamp(0.62f + (1.0f - edge) * 0.38f, 0.0f, 1.0f);
                                p.r = 1.00f;
                                p.g = std::clamp(0.76f + glow * 0.20f, 0.0f, 1.0f);
                                p.b = std::clamp(0.32f + glow * 0.28f, 0.0f, 1.0f);
                                p.a = 1.0f;
                                p.rough = 0.14f;
                                p.height = 0.42f * glow;
                            }
                        } else if (s == 14) {
                            // Tablas de roble catedral 256x256: juntas biseladas, vetas en arco, nudos y clavos
                            int row = static_cast<int>(floorf(v * 4.0f));
                            float rv = v * 4.0f - row;
                            float ru = u * 2.0f + ((row & 1) ? 0.5f : 0.0f);
                            int colIdx = static_cast<int>(floorf(ru));
                            float ruj = ru - colIdx;
                            float seamH = std::min(rv, 1.0f - rv);
                            float seamV = std::min(ruj, 1.0f - ruj);
                            float bevel = std::clamp(std::min(seamH, seamV * 1.6f) * 14.0f, 0.0f, 1.0f);
                            bool seam = (seamH < 0.035f || seamV < 0.018f);

                            float knotX = ruj - 0.65f, knotY = rv - 0.52f;
                            float knotDist = sqrtf(knotX * knotX * 0.4f + knotY * knotY * 2.5f);
                            float knot = expf(-knotDist * knotDist * 28.0f) * ((wrapHash(colIdx, row, 8, 1451u) > 0.55f) ? 1.0f : 0.0f);
                            float ring = sinf((rv * 5.2f + tileFbm(u * 0.45f, v * 3.5f, 8, 3, 1409u + row * 19u) * 2.8f + knot * 2.4f) * 6.28318f) * 0.5f + 0.5f;
                            float streak = tileFbm(u * 0.25f, v * 8.0f, 16, 2, 1433u + row * 11u);
                            float grain = ring * 0.55f + streak * 0.35f + micro * 0.10f;
                            float plankTone = 0.84f + 0.28f * wrapHash(colIdx, row, 8, 1423u);

                            bool nail = false;
                            if ((fabsf(ruj - 0.07f) < 0.016f || fabsf(ruj - 0.93f) < 0.016f) &&
                                (fabsf(rv - 0.25f) < 0.038f || fabsf(rv - 0.75f) < 0.038f)) {
                                nail = true;
                            }

                            if (seam) {
                                p.r = 0.18f; p.g = 0.11f; p.b = 0.06f;
                                p.rough = 0.94f; p.height = 0.08f;
                            } else if (nail) {
                                p.r = 0.14f; p.g = 0.14f; p.b = 0.16f;
                                p.rough = 0.35f; p.height = 0.90f;
                            } else {
                                float colMul = plankTone * (0.76f + grain * 0.34f - knot * 0.22f) * (0.72f + 0.28f * bevel);
                                p.r = std::clamp(0.58f * colMul, 0.0f, 1.0f);
                                p.g = std::clamp(0.39f * colMul, 0.0f, 1.0f);
                                p.b = std::clamp(0.21f * colMul, 0.0f, 1.0f);
                                p.rough = 0.48f + (1.0f - grain) * 0.22f;
                                p.height = std::clamp((0.52f + grain * 0.36f - knot * 0.12f) * (0.55f + 0.45f * bevel), 0.12f, 0.98f);
                            }
                        }
                        base[y * kTexSize + x] = p;
                    }
                }
            }

            // Estampar 480 briznas curvas sobre césped superior (s == 0) y mechones colgantes en s == 1
            if (s == 0) {
                for (int i = 0; i < 480; ++i) {
                    float bx = wrapHash(i, 3, 256, 2003u) * kTexSize;
                    float by = wrapHash(i, 7, 256, 2011u) * kTexSize;
                    float len = 7.0f + wrapHash(i, 11, 256, 2017u) * 9.0f;
                    float wid = 1.6f + wrapHash(i, 13, 256, 2027u) * 1.4f;
                    float crv = (wrapHash(i, 17, 256, 2029u) - 0.5f) * 4.5f;
                    float ang = wrapHash(i, 19, 256, 2039u) * 6.28318f;
                    float vTone = wrapHash(i, 23, 256, 2053u);
                    stampBlade(base, bx, by, len, wid, crv, ang,
                               0.13f + vTone * 0.08f, 0.36f + vTone * 0.14f, 0.09f + vTone * 0.05f,
                               0.26f + vTone * 0.14f, 0.56f + vTone * 0.18f, 0.14f + vTone * 0.07f,
                               0.72f, 0.38f + vTone * 0.14f);
                }
            } else if (s == 1) {
                for (int i = 0; i < 140; ++i) {
                    float bx = wrapHash(i, 5, 256, 2111u) * kTexSize;
                    float by = 6.0f + wrapHash(i, 9, 256, 2113u) * 34.0f;
                    float len = 14.0f + wrapHash(i, 15, 256, 2129u) * 18.0f;
                    float wid = 2.0f + wrapHash(i, 21, 256, 2131u) * 1.6f;
                    float crv = (wrapHash(i, 27, 256, 2137u) - 0.5f) * 5.0f;
                    float ang = 1.5708f + (wrapHash(i, 31, 256, 2141u) - 0.5f) * 0.42f;
                    stampBlade(base, bx, by, len, wid, crv, ang,
                               0.14f, 0.38f, 0.10f, 0.28f, 0.56f, 0.15f, 0.70f, 0.35f);
                }
            }

            albMips[s * kMips].resize(kTexSize * kTexSize * 4);
            nhMips[s * kMips].resize(kTexSize * kTexSize * 4);

            // Filtro normal Sobel 3x3 de alta precisión
            const float normGain = (s == 3 || s == 4 || s == 14) ? 5.4f : 4.0f;
            for (int y = 0; y < kTexSize; ++y) {
                int ym = (y - 1 + kTexSize) % kTexSize;
                int yp = (y + 1) % kTexSize;
                for (int x = 0; x < kTexSize; ++x) {
                    int xm = (x - 1 + kTexSize) % kTexSize;
                    int xp = (x + 1) % kTexSize;
                    const TexelPBR& c = base[y * kTexSize + x];

                    float h00 = base[ym * kTexSize + xm].height, h10 = base[ym * kTexSize + x].height, h20 = base[ym * kTexSize + xp].height;
                    float h01 = base[y  * kTexSize + xm].height,                                        h21 = base[y  * kTexSize + xp].height;
                    float h02 = base[yp * kTexSize + xm].height, h12 = base[yp * kTexSize + x].height, h22 = base[yp * kTexSize + xp].height;

                    float dX = ((h20 + 2.0f * h21 + h22) - (h00 + 2.0f * h01 + h02)) * 0.25f * normGain;
                    float dY = ((h02 + 2.0f * h12 + h22) - (h00 + 2.0f * h10 + h20)) * 0.25f * normGain;
                    float nx = -dX, ny = -dY, nz = 1.0f;
                    float invL = 1.0f / sqrtf(nx * nx + ny * ny + nz * nz);
                    nx *= invL; ny *= invL;

                    size_t idx = static_cast<size_t>(y * kTexSize + x) * 4u;
                    albMips[s * kMips][idx + 0] = toU8(c.r);
                    albMips[s * kMips][idx + 1] = toU8(c.g);
                    albMips[s * kMips][idx + 2] = toU8(c.b);
                    albMips[s * kMips][idx + 3] = toU8(c.a);

                    nhMips[s * kMips][idx + 0] = toU8(nx * 0.5f + 0.5f);
                    nhMips[s * kMips][idx + 1] = toU8(ny * 0.5f + 0.5f);
                    nhMips[s * kMips][idx + 2] = toU8(c.rough);
                    nhMips[s * kMips][idx + 3] = toU8(c.height);
                }
            }

            albInit[s * kMips] = { albMips[s * kMips].data(), kTexSize * 4u, 0 };
            nhInit[s * kMips]  = { nhMips[s * kMips].data(),  kTexSize * 4u, 0 };

            // Cadena de 9 mipmaps 2x2 con renormalización de normales tangentes
            for (int m = 1; m < kMips; ++m) {
                int mw = std::max(1, kTexSize >> m);
                int pw = std::max(1, kTexSize >> (m - 1));
                const auto& prevA = albMips[s * kMips + (m - 1)];
                const auto& prevN = nhMips[s * kMips + (m - 1)];
                auto& curA = albMips[s * kMips + m];
                auto& curN = nhMips[s * kMips + m];
                curA.resize(mw * mw * 4);
                curN.resize(mw * mw * 4);
                for (int y = 0; y < mw; ++y) {
                    for (int x = 0; x < mw; ++x) {
                        int x0 = x * 2, y0 = y * 2;
                        int x1 = std::min(pw - 1, x0 + 1), y1 = std::min(pw - 1, y0 + 1);
                        size_t i00 = static_cast<size_t>(y0 * pw + x0) * 4u;
                        size_t i10 = static_cast<size_t>(y0 * pw + x1) * 4u;
                        size_t i01 = static_cast<size_t>(y1 * pw + x0) * 4u;
                        size_t i11 = static_cast<size_t>(y1 * pw + x1) * 4u;
                        size_t dst = static_cast<size_t>(y * mw + x) * 4u;
                        for (int ch = 0; ch < 4; ++ch) {
                            curA[dst + ch] = static_cast<uint8_t>((prevA[i00 + ch] + prevA[i10 + ch] + prevA[i01 + ch] + prevA[i11 + ch]) / 4);
                        }
                        float avgNx = ((prevN[i00 + 0] + prevN[i10 + 0] + prevN[i01 + 0] + prevN[i11 + 0]) * (0.25f / 255.0f)) * 2.0f - 1.0f;
                        float avgNy = ((prevN[i00 + 1] + prevN[i10 + 1] + prevN[i01 + 1] + prevN[i11 + 1]) * (0.25f / 255.0f)) * 2.0f - 1.0f;
                        float lenSq = avgNx * avgNx + avgNy * avgNy;
                        if (lenSq > 0.98f) {
                            float inv = 0.99f / sqrtf(lenSq);
                            avgNx *= inv; avgNy *= inv;
                        }
                        curN[dst + 0] = toU8(avgNx * 0.5f + 0.5f);
                        curN[dst + 1] = toU8(avgNy * 0.5f + 0.5f);
                        curN[dst + 2] = static_cast<uint8_t>((prevN[i00 + 2] + prevN[i10 + 2] + prevN[i01 + 2] + prevN[i11 + 2]) / 4);
                        curN[dst + 3] = static_cast<uint8_t>((prevN[i00 + 3] + prevN[i10 + 3] + prevN[i01 + 3] + prevN[i11 + 3]) / 4);
                    }
                }
                albInit[s * kMips + m] = { curA.data(), static_cast<UINT>(mw * 4), 0 };
                nhInit[s * kMips + m]  = { curN.data(), static_cast<UINT>(mw * 4), 0 };
            }
        }

        D3D11_TEXTURE2D_DESC td{};
        td.Width            = kTexSize;
        td.Height           = kTexSize;
        td.MipLevels        = kMips;
        td.ArraySize        = kSlices;
        td.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage            = D3D11_USAGE_IMMUTABLE;
        td.BindFlags        = D3D11_BIND_SHADER_RESOURCE;

        if (SUCCEEDED(g_pd3dDevice->CreateTexture2D(&td, albInit.data(), &g_blockAlbedoTex)) && g_blockAlbedoTex) {
            D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format                         = td.Format;
            srvd.ViewDimension                  = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
            srvd.Texture2DArray.MipLevels       = kMips;
            srvd.Texture2DArray.ArraySize       = kSlices;
            g_pd3dDevice->CreateShaderResourceView(g_blockAlbedoTex, &srvd, &g_blockAlbedoSRV);
        }
        if (SUCCEEDED(g_pd3dDevice->CreateTexture2D(&td, nhInit.data(), &g_blockNHTex)) && g_blockNHTex) {
            D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format                         = td.Format;
            srvd.ViewDimension                  = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
            srvd.Texture2DArray.MipLevels       = kMips;
            srvd.Texture2DArray.ArraySize       = kSlices;
            g_pd3dDevice->CreateShaderResourceView(g_blockNHTex, &srvd, &g_blockNHSRV);
        }
        McLog("Procedural 256x256 PBR Texture2DArrays (%d slices, %d mips) generated cleanly.", kSlices, kMips);
    }

    RebuildShadowMap(g_shadowSize);
    return true;
}

void CleanupPipeline() {
    g_LodSectors.clear();
    g_Chunks.clear();
    if (g_shadowSRV)          { g_shadowSRV->Release();          g_shadowSRV = nullptr; }
    if (g_shadowDSV)          { g_shadowDSV->Release();          g_shadowDSV = nullptr; }
    if (g_shadowTex)          { g_shadowTex->Release();          g_shadowTex = nullptr; }
    if (g_animalIB)           { g_animalIB->Release();           g_animalIB = nullptr; }
    if (g_animalVB)           { g_animalVB->Release();           g_animalVB = nullptr; }
    if (g_unitCubeIB)         { g_unitCubeIB->Release();         g_unitCubeIB = nullptr; }
    if (g_unitCubeVB)         { g_unitCubeVB->Release();         g_unitCubeVB = nullptr; }
    if (g_blockNHSRV)         { g_blockNHSRV->Release();         g_blockNHSRV = nullptr; }
    if (g_blockNHTex)         { g_blockNHTex->Release();         g_blockNHTex = nullptr; }
    if (g_blockAlbedoSRV)     { g_blockAlbedoSRV->Release();     g_blockAlbedoSRV = nullptr; }
    if (g_blockAlbedoTex)     { g_blockAlbedoTex->Release();     g_blockAlbedoTex = nullptr; }
    if (g_samplerBlockWrap)   { g_samplerBlockWrap->Release();   g_samplerBlockWrap = nullptr; }
    if (g_samplerShadowCmp)   { g_samplerShadowCmp->Release();   g_samplerShadowCmp = nullptr; }
    if (g_samplerPoint)       { g_samplerPoint->Release();       g_samplerPoint = nullptr; }
    if (g_samplerLinear)      { g_samplerLinear->Release();      g_samplerLinear = nullptr; }
    if (g_blendAlpha)         { g_blendAlpha->Release();         g_blendAlpha = nullptr; }
    if (g_rasterWire)         { g_rasterWire->Release();         g_rasterWire = nullptr; }
    if (g_rasterShadow)       { g_rasterShadow->Release();       g_rasterShadow = nullptr; }
    if (g_rasterNoCull)       { g_rasterNoCull->Release();       g_rasterNoCull = nullptr; }
    if (g_rasterSolid)        { g_rasterSolid->Release();        g_rasterSolid = nullptr; }
    if (g_depthDisabledState)     { g_depthDisabledState->Release();     g_depthDisabledState = nullptr; }
    if (g_depthLessEqualReadOnly) { g_depthLessEqualReadOnly->Release(); g_depthLessEqualReadOnly = nullptr; }
    if (g_depthReadOnlyState)     { g_depthReadOnlyState->Release();     g_depthReadOnlyState = nullptr; }
    if (g_depthDefaultState)      { g_depthDefaultState->Release();      g_depthDefaultState = nullptr; }
    if (g_postCB)             { g_postCB->Release();             g_postCB = nullptr; }
    if (g_voxelCB)            { g_voxelCB->Release();            g_voxelCB = nullptr; }
    if (g_inputLayout)        { g_inputLayout->Release();        g_inputLayout = nullptr; }
    if (g_psPost)             { g_psPost->Release();             g_psPost = nullptr; }
    if (g_psBloomBlurV)       { g_psBloomBlurV->Release();       g_psBloomBlurV = nullptr; }
    if (g_psBloomBlurH)       { g_psBloomBlurH->Release();       g_psBloomBlurH = nullptr; }
    if (g_psBloomBright)      { g_psBloomBright->Release();      g_psBloomBright = nullptr; }
    if (g_psSky)              { g_psSky->Release();              g_psSky = nullptr; }
    if (g_vsSky)              { g_vsSky->Release();              g_vsSky = nullptr; }
    if (g_vsScreen)           { g_vsScreen->Release();           g_vsScreen = nullptr; }
    if (g_psWeather)          { g_psWeather->Release();          g_psWeather = nullptr; }
    if (g_vsWeather)          { g_vsWeather->Release();          g_vsWeather = nullptr; }
    if (g_psWater)            { g_psWater->Release();            g_psWater = nullptr; }
    if (g_psVoxel)            { g_psVoxel->Release();            g_psVoxel = nullptr; }
    if (g_psShadow)           { g_psShadow->Release();           g_psShadow = nullptr; }
    if (g_vsShadow)           { g_vsShadow->Release();           g_vsShadow = nullptr; }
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
        case WM_CLOSE:
            DestroyWindow(hWnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

} // namespace

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int) {
    g_mcLogFile = fopen("minecraft.log", "w");
    McLog("=== VoxelCraft BSL-Style D3D11 Engine Start ===");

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
        L"VoxelCraft BSL Shaders - Sombras Suaves + Agua Refractiva + Nubes Volumetricas",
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
        if (g_mcLogFile) fclose(g_mcLogFile);
        return 1;
    }

    std::string gpuAdapterStr;
    {
        IDXGIDevice* dxgiDev = nullptr;
        if (SUCCEEDED(g_pd3dDevice->QueryInterface(IID_PPV_ARGS(&dxgiDev))) && dxgiDev) {
            IDXGIAdapter* ad = nullptr;
            if (SUCCEEDED(dxgiDev->GetAdapter(&ad)) && ad) {
                DXGI_ADAPTER_DESC desc{};
                if (SUCCEEDED(ad->GetDesc(&desc))) {
                    char gpuName[128]{};
                    WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, gpuName, sizeof(gpuName), nullptr, nullptr);
                    gpuAdapterStr = gpuName;
                    McLog("GPU Adapter: %s (%ux%u)", gpuName, g_ScreenWidth, g_ScreenHeight);
                }
                ad->Release();
            }
            dxgiDev->Release();
        }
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

    int   renderDist     = 24;     // Hasta 64 chunks (1km) con horizonte Multi-LOD
    float timeOfDay      = 0.272f; // Hora dorada SEUS (atardecer / amanecer dramático)
    bool  autoDayCycle   = false;
    bool  isIntelGpu     = (gpuAdapterStr.find("Intel") != std::string::npos || gpuAdapterStr.find("UHD") != std::string::npos);
    int   shadowQuality  = isIntelGpu ? 0 : 1; // 0=1024px (UHD), 1=2048px, 2=4096px
    if (isIntelGpu) {
        RebuildShadowMap(1024);
    }
    float godRayStrength = 0.78f;
    float bloomStrength  = 0.42f;
    bool  enableFXAA     = true;
    bool  volClouds      = true;
    bool  torchEnabled   = false;
    float rainStrength   = 0.0f;
    float snowStrength   = 0.0f;
    float sensitivity    = 0.0024f;
    bool  flyMode        = false;

    Vec3 playerPos(8.5f, 22.0f, 8.5f);
    float camYaw   = 1.02f;
    float camPitch = 0.03f;
    float velY     = 0.0f;
    bool  grounded = false;

    auto resetWorld = [&](uint32_t newSeed) {
        g_WorldSeed = newSeed;
        g_Chunks.clear();
        g_LodSectors.clear();
        g_Animals.clear();

        int bestX = 8, bestZ = 8, bestH = ComputeTerrainHeight(8, 8);
        int bestScore = -100000;
        for (int sx = -64; sx <= 64; sx += 4) {
            for (int sz = -64; sz <= 64; sz += 4) {
                int gh = ComputeTerrainHeight(sx, sz);
                if (gh < kWaterLevel + 3 || gh > kWaterLevel + 12) continue;
                int sxp = ComputeTerrainHeight(sx + 2, sz);
                int sxm = ComputeTerrainHeight(sx - 2, sz);
                int szp = ComputeTerrainHeight(sx, sz + 2);
                int szm = ComputeTerrainHeight(sx, sz - 2);
                int locSlope = std::max(std::max(abs(sxp - gh), abs(sxm - gh)), std::max(abs(szp - gh), abs(szm - gh)));
                if (locSlope > 3) continue;

                int waterHits = 0, peakHits = 0;
                for (int d = 16; d <= 88; d += 8) {
                    int tx = sx + static_cast<int>(roundf(0.91f * d));
                    int tz = sz + static_cast<int>(roundf(0.39f * d));
                    int th = ComputeTerrainHeight(tx, tz);
                    if (th <= kWaterLevel) ++waterHits;
                    if (th >= 32) { ++peakHits; if (th >= 40) ++peakHits; }
                }
                int sc = (waterHits > 0 ? 40 + std::min(waterHits, 5) * 8 : 0) + (peakHits > 0 ? 45 + std::min(peakHits, 6) * 8 : 0) - locSlope * 6;
                if (sc > bestScore) {
                    bestScore = sc;
                    bestX = sx; bestZ = sz; bestH = gh;
                }
            }
        }
        playerPos = { bestX + 0.5f, static_cast<float>(std::max(bestH + 2, kWaterLevel + 4)), bestZ + 0.5f };
        camYaw = 1.02f;
        camPitch = 0.03f;
        velY = 0.0f;
        int detailDist = std::min(renderDist, 6);
        UpdateChunksAroundPlayer(playerPos, std::min(detailDist, 3), true);
        UpdateDistantSectors(playerPos, renderDist, detailDist, true);
    };
    resetWorld(g_WorldSeed);

    bool  playing      = false;
    int   selectedSlot = 0;
    const uint8_t hotbarBlocks[9] = { BLK_GRASS, BLK_DIRT, BLK_STONE, BLK_WOOD, BLK_PLANKS, BLK_SAND, BLK_GOLD, BLK_GLOWSTONE, BLK_WATER };
    const char*   hotbarNames[9]  = { "Cesped", "Tierra", "Piedra", "Tronco", "Tablas", "Arena", "Oro", "Linterna", "Agua" };
    const ImU32   hotbarCols[9]   = {
        IM_COL32(78, 158, 58, 255),
        IM_COL32(118, 79, 48, 255),
        IM_COL32(128, 133, 143, 255),
        IM_COL32(92, 59, 33, 255),
        IM_COL32(166, 114, 64, 255),
        IM_COL32(214, 196, 143, 255),
        IM_COL32(248, 200, 56, 255),
        IM_COL32(255, 204, 102, 255),
        IM_COL32(42, 148, 208, 255)
    };

    bool prevEsc = false, prevF = false, prevL = false, prevLmb = false, prevRmb = false;
    POINT lastCenter{};
    uint64_t frameCount = 0;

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

        if (IsIconic(hwnd)) {
            Sleep(16);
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

        bool curF = (GetAsyncKeyState('F') & 0x8000) != 0;
        if (curF && !prevF && playing) { flyMode = !flyMode; velY = 0.0f; }
        prevF = curF;

        bool curL = (GetAsyncKeyState('L') & 0x8000) != 0;
        if (curL && !prevL) { torchEnabled = !torchEnabled; }
        prevL = curL;

        for (int k = 0; k < 9; ++k) {
            if (GetAsyncKeyState('1' + k) & 0x8000) selectedSlot = k;
        }
        if (g_MouseWheelDelta != 0) {
            selectedSlot = (selectedSlot - (g_MouseWheelDelta > 0 ? 1 : -1) + 9) % 9;
            g_MouseWheelDelta = 0;
        }

        const int detailDist = std::min(renderDist, 6);
        UpdateChunksAroundPlayer(playerPos, detailDist, false);
        UpdateDistantSectors(playerPos, renderDist, detailDist, false);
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

        // Ciclo solar 24h completo: 0.00 = medianoche, 0.25 = amanecer, 0.50 = mediodía, 0.75 = atardecer
        float phi = (timeOfDay - 0.25f) * 2.0f * 3.14159265f;
        float elev = sinf(phi);
        Vec3 rawSunDir = Normalize({ cosf(phi), elev, 0.42f });
        float dayFactor = std::clamp((elev + 0.14f) / 0.36f, 0.0f, 1.0f);
        float nightFactor = 1.0f - dayFactor;
        float sunset = std::clamp(1.0f - fabsf(elev) / 0.38f, 0.0f, 1.0f) * dayFactor;

        Vec3 shadowDir = (elev >= -0.05f)
            ? Normalize({ cosf(phi), std::max(0.16f, elev), 0.42f })
            : Normalize({ -cosf(phi), std::max(0.28f, -elev * 0.8f + 0.25f), -0.42f });

        auto lerpV4 = [](Vec4 a, Vec4 b, float t) -> Vec4 {
            return { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, 1.0f };
        };
        auto lerpV3 = [](Vec3 a, Vec3 b, float t) -> Vec3 {
            return { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t };
        };
        Vec3 noonSun{2.55f, 2.40f, 2.15f}, goldSun{3.25f, 1.38f, 0.46f}, moonLight{0.32f, 0.50f, 0.88f};
        Vec3 activeLightCol = lerpV3(moonLight, lerpV3(noonSun, goldSun, sunset), dayFactor);
        if (rainStrength > 0.01f) {
            activeLightCol = lerpV3(activeLightCol, Vec3{1.15f, 1.25f, 1.42f} * (0.25f + 0.75f * dayFactor), rainStrength * 0.72f);
        }

        Vec4 skyHorizon = lerpV4({0.03f, 0.05f, 0.12f, 1.0f}, lerpV4({0.56f, 0.78f, 0.98f, 1.0f}, {1.00f, 0.54f, 0.22f, 1.0f}, sunset), dayFactor);
        Vec4 skyZenith  = lerpV4({0.008f, 0.015f, 0.045f, 1.0f}, lerpV4({0.10f, 0.36f, 0.82f, 1.0f}, {0.06f, 0.16f, 0.34f, 1.0f}, sunset), dayFactor);
        if (rainStrength > 0.01f) {
            skyHorizon = lerpV4(skyHorizon, {0.36f, 0.42f, 0.48f, 1.0f}, rainStrength * 0.68f);
            skyZenith  = lerpV4(skyZenith,  {0.20f, 0.26f, 0.34f, 1.0f}, rainStrength * 0.68f);
        }
        skyHorizon.w = nightFactor;
        skyZenith.w  = timeSec;

        Vec3 camFwd   = Normalize(forwardVec);
        Vec3 camRight = Normalize(Cross({0.0f, 1.0f, 0.0f}, camFwd));
        Vec3 camUp    = Cross(camFwd, camRight);

        constexpr float kNearZ = 0.15f;
        const float kFarZ = std::max(360.0f, static_cast<float>(renderDist * kChunkSize) * 1.55f);
        float aspect = static_cast<float>(g_ScreenWidth) / static_cast<float>(std::max<UINT>(1, g_ScreenHeight));
        float fovRad = 72.0f * (3.14159265f / 180.0f);
        Mat4 view     = Mat4::LookToLH(eyePos, camFwd, {0.0f, 1.0f, 0.0f});
        Mat4 proj     = Mat4::PerspectiveFovLH(fovRad, aspect, kNearZ, kFarZ);
        Mat4 viewProj = view * proj;

        // Texel-snapped directional shadow frustum (sin temblor de sombras al caminar)
        constexpr float kShadowSpan = 168.0f;
        Vec3 shUp = (fabsf(shadowDir.y) > 0.96f) ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
        Vec3 shFwd{ -shadowDir.x, -shadowDir.y, -shadowDir.z };
        Vec3 shRight = Normalize(Cross(shUp, shFwd));
        Vec3 shOrthoUp = Cross(shFwd, shRight);
        float texelWorld = kShadowSpan / static_cast<float>(std::max(g_shadowSize, 512));
        float snX = floorf(Dot(playerPos, shRight) / texelWorld + 0.5f) * texelWorld;
        float snY = floorf(Dot(playerPos, shOrthoUp) / texelWorld + 0.5f) * texelWorld;
        Vec3 snappedFocus = shRight * snX + shOrthoUp * snY + shFwd * Dot(playerPos, shFwd);
        Mat4 lightView = Mat4::LookToLH(snappedFocus + shadowDir * 135.0f, shFwd, shUp);
        Mat4 lightProj = Mat4::OrthoLH(kShadowSpan, kShadowSpan, 1.0f, 300.0f);
        Mat4 lightViewProj = lightView * lightProj;

        Vec3 reflEye(eyePos.x, 2.0f * kWaterY - eyePos.y, eyePos.z);
        Vec3 reflFwd = Normalize(Vec3(camFwd.x, -camFwd.y, camFwd.z));
        Vec3 reflRight = Normalize(Cross({0.0f, 1.0f, 0.0f}, reflFwd));
        Vec3 reflUp = Cross(reflFwd, reflRight);
        Mat4 reflViewProj = Mat4::LookToLH(reflEye, reflFwd, {0.0f, 1.0f, 0.0f}) * proj;

        UINT animalIndexCount = UploadAnimalsMesh(playerPos, timeSec, nightFactor);
        float fogDist = static_cast<float>(renderDist * kChunkSize);
        bool eyeUnderwater = (GetWorldBlock(
            static_cast<int>(floorf(eyePos.x)),
            static_cast<int>(floorf(eyePos.y)),
            static_cast<int>(floorf(eyePos.z))
        ) == BLK_WATER) || (eyePos.y < kWaterY && inWater);

        float activeTorch = torchEnabled ? 1.0f : ((hotbarBlocks[selectedSlot] == BLK_GLOWSTONE) ? 0.65f : 0.0f);
        Vec3 handTorchPos = eyePos + camRight * 0.35f + camFwd * 0.45f - camUp * 0.22f;

        auto updatePostCB = [&](const Vec3& fwd, const Vec3& rgt, const Vec3& up, float sunU, float sunV, float sunVis) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(g_pd3dDeviceContext->Map(g_postCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                auto* cb = static_cast<PostCB*>(m.pData);
                cb->sunScreenUV  = {sunU, sunV, sunVis, godRayStrength};
                cb->camForward   = {fwd.x, fwd.y, fwd.z, 0};
                cb->camRight     = {rgt.x, rgt.y, rgt.z, 0};
                cb->camUp        = {up.x,  up.y,  up.z,  0};
                cb->sunDir       = {rawSunDir.x, rawSunDir.y, rawSunDir.z, rainStrength};
                cb->sunColor     = {activeLightCol.x, activeLightCol.y, activeLightCol.z, 1.0f};
                cb->skyHorizon   = skyHorizon;
                cb->skyZenith    = {skyZenith.x, skyZenith.y, skyZenith.z, nightFactor};
                cb->postSettings = {aspect, tanf(fovRad * 0.5f), timeSec, eyeUnderwater ? 1.0f : 0.0f};
                cb->postExtras   = {bloomStrength, enableFXAA ? 1.0f : 0.0f, rainStrength, volClouds ? 1.0f : 0.0f};
                g_pd3dDeviceContext->Unmap(g_postCB, 0);
            }
        };

        auto drawSky = [&](const Vec3& fwd, const Vec3& rgt, const Vec3& up, float sunU, float sunV, float sunVis) {
            updatePostCB(fwd, rgt, up, sunU, sunV, sunVis);
            g_pd3dDeviceContext->OMSetDepthStencilState(g_depthLessEqualReadOnly, 0);
            g_pd3dDeviceContext->RSSetState(g_rasterSolid);
            g_pd3dDeviceContext->IASetInputLayout(nullptr);
            g_pd3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            g_pd3dDeviceContext->VSSetShader(g_vsSky, nullptr, 0);
            g_pd3dDeviceContext->PSSetShader(g_psSky, nullptr, 0);
            g_pd3dDeviceContext->PSSetConstantBuffers(0, 1, &g_postCB);
            g_pd3dDeviceContext->Draw(3, 0);
        };

        const Vec4 noInner{0.0f, -1.0f, 0.0f, -1.0f};
        const Vec4 noOuter{-1e9f, 1e9f, -1e9f, 1e9f};
        const int pcx = FloorDiv(static_cast<int>(floorf(playerPos.x)), kChunkSize);
        const int pcz = FloorDiv(static_cast<int>(floorf(playerPos.z)), kChunkSize);

        int completeDetailRad = -1;
        for (int r = 0; r <= detailDist; ++r) {
            bool ringOk = true;
            for (int dx = -r; dx <= r && ringOk; ++dx) {
                for (int dz = -r; dz <= r && ringOk; ++dz) {
                    if (abs(dx) != r && abs(dz) != r) continue;
                    auto it = g_Chunks.find(PackChunkKey(pcx + dx, pcz + dz));
                    if (it == g_Chunks.end() || it->second->dirty) ringOk = false;
                }
            }
            if (ringOk) completeDetailRad = r;
            else break;
        }
        auto makeClipBox = [&](int cRad, float inset) -> Vec4 {
            if (cRad < 0) return noInner;
            return {
                static_cast<float>((pcx - cRad) * kChunkSize) + inset,
                static_cast<float>((pcx + cRad + 1) * kChunkSize) - inset,
                static_cast<float>((pcz - cRad) * kChunkSize) + inset,
                static_cast<float>((pcz + cRad + 1) * kChunkSize) - inset
            };
        };
        const Vec4 detailBox = makeClipBox(completeDetailRad, 0.002f);
        const Vec4 lod1BoxIn = makeClipBox(std::min(renderDist, 18), 0.002f);
        const Vec4 lod2BoxIn = makeClipBox(std::min(renderDist, 36), 0.002f);
        const Vec4 lod1Out   = makeClipBox(std::min(renderDist, 18), -0.002f);
        const Vec4 lod2Out   = makeClipBox(std::min(renderDist, 36), -0.002f);
        const Vec4 farOut    = makeClipBox(renderDist, -0.002f);

        auto setVoxelCB = [&](const Mat4& world, const Mat4& vp, const Vec3& cPos, float clipAbove,
                              const Vec4& innerClip = {0.0f, -1.0f, 0.0f, -1.0f},
                              const Vec4& outerClip = {-1e9f, 1e9f, -1e9f, 1e9f}) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(g_pd3dDeviceContext->Map(g_voxelCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                auto* cb = static_cast<VoxelCB*>(m.pData);
                cb->world         = world.Transpose();
                cb->viewProj      = vp.Transpose();
                cb->reflViewProj  = reflViewProj.Transpose();
                cb->lightViewProj = lightViewProj.Transpose();
                cb->sunDir        = {shadowDir.x, shadowDir.y, shadowDir.z, rainStrength};
                cb->sunColor      = {activeLightCol.x, activeLightCol.y, activeLightCol.z, 1.0f};
                cb->skyHorizon    = skyHorizon;
                cb->skyZenith     = skyZenith;
                cb->camPos        = {cPos.x, cPos.y, cPos.z, kWaterY};
                cb->torchPos      = {handTorchPos.x, handTorchPos.y, handTorchPos.z, activeTorch};
                cb->renderParams  = {clipAbove, fogDist, 1.0f / static_cast<float>(g_shadowSize), static_cast<float>(shadowQuality > 0 ? 2 : 1)};
                cb->projParams    = {kNearZ, kFarZ, 1.0f / static_cast<float>(std::max<UINT>(1, g_ScreenWidth)), 1.0f / static_cast<float>(std::max<UINT>(1, g_ScreenHeight))};
                cb->lodInnerClip  = innerClip;
                cb->lodOuterClip  = outerClip;
                cb->weatherParams = {
                    snowStrength,
                    0.16f + 0.06f * sinf(timeSec * 0.45f),
                    0.10f + 0.04f * cosf(timeSec * 0.35f),
                    rainStrength
                };
                g_pd3dDeviceContext->Unmap(g_voxelCB, 0);
            }
        };

        UINT mainDrawCalls = 0;
        auto drawChunks = [&](const Mat4& vp, const Vec3& cPos, float clipAbove, bool isShadowPass) {
            g_pd3dDeviceContext->IASetInputLayout(g_inputLayout);
            g_pd3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            g_pd3dDeviceContext->VSSetShader(isShadowPass ? g_vsShadow : g_vsVoxel, nullptr, 0);
            g_pd3dDeviceContext->VSSetConstantBuffers(0, 1, &g_voxelCB);
            g_pd3dDeviceContext->PSSetShader(isShadowPass ? g_psShadow : g_psVoxel, nullptr, 0);
            g_pd3dDeviceContext->PSSetConstantBuffers(0, 1, &g_voxelCB);
            ID3D11ShaderResourceView* texSrvs[2] = { g_blockAlbedoSRV, g_blockNHSRV };
            g_pd3dDeviceContext->PSSetShaderResources(4, 2, texSrvs);
            g_pd3dDeviceContext->PSSetSamplers(3, 1, &g_samplerBlockWrap);
            setVoxelCB(Mat4::Identity(), vp, cPos, clipAbove, noInner, noOuter);

            Frustum fr = Frustum::Extract(vp);
            UINT stride = sizeof(VoxelVertex), offset = 0;
            for (const auto& kv : g_Chunks) {
                const Chunk& ch = *kv.second;
                if (!ch.solidVB || !ch.solidIB || ch.solidIndexCount == 0) continue;
                Vec3 chCenter(ch.cx * 16.0f + 8.0f, kChunkHeight * 0.5f, ch.cz * 16.0f + 8.0f);
                if (isShadowPass) {
                    if (fabsf(chCenter.x - playerPos.x) > 96.0f || fabsf(chCenter.z - playerPos.z) > 96.0f) continue;
                } else {
                    if (abs(ch.cx - pcx) > completeDetailRad || abs(ch.cz - pcz) > completeDetailRad) continue;
                    if (!fr.IntersectsSphere(chCenter, 40.0f)) continue;
                }
                g_pd3dDeviceContext->IASetVertexBuffers(0, 1, &ch.solidVB, &stride, &offset);
                g_pd3dDeviceContext->IASetIndexBuffer(ch.solidIB, DXGI_FORMAT_R32_UINT, 0);
                g_pd3dDeviceContext->DrawIndexed(ch.solidIndexCount, 0, 0);
                if (!isShadowPass && clipAbove < 0.5f) ++mainDrawCalls;
            }

            if (animalIndexCount > 0) {
                g_pd3dDeviceContext->IASetVertexBuffers(0, 1, &g_animalVB, &stride, &offset);
                g_pd3dDeviceContext->IASetIndexBuffer(g_animalIB, DXGI_FORMAT_R32_UINT, 0);
                g_pd3dDeviceContext->DrawIndexed(animalIndexCount, 0, 0);
                if (!isShadowPass && clipAbove < 0.5f) ++mainDrawCalls;
            }
        };

        auto drawDistantSolid = [&](const Mat4& vp, const Vec3& cPos, float clipAbove, int maxLod) {
            if (g_LodSectors.empty() || renderDist <= completeDetailRad) return;
            Frustum fr = Frustum::Extract(vp);
            UINT stride = sizeof(VoxelVertex), offset = 0;
            for (int lod = 1; lod <= maxLod; ++lod) {
                if (lod == 2 && renderDist <= 18) continue;
                if (lod == 3 && renderDist <= 36) continue;
                const int span = (lod == 1 ? 4 : (lod == 2 ? 8 : 16)) * 16;
                const float rad = span * 0.78f + 36.0f;
                const Vec4& inB  = (lod == 1) ? detailBox : ((lod == 2) ? lod1BoxIn : lod2BoxIn);
                const Vec4& outB = (lod == 1) ? lod1Out   : ((lod == 2) ? lod2Out   : farOut);
                if (inB.x < inB.y && outB.x >= inB.x && outB.y <= inB.y) continue;
                setVoxelCB(Mat4::Identity(), vp, cPos, clipAbove, inB, outB);

                for (const auto& kv : g_LodSectors) {
                    const DistantSector& sec = *kv.second;
                    if (sec.lod != lod || !sec.solidVB || !sec.solidIB || sec.solidIndexCount == 0) continue;
                    Vec3 sCenter(sec.sx * span + span * 0.5f, kChunkHeight * 0.5f, sec.sz * span + span * 0.5f);
                    if (!fr.IntersectsSphere(sCenter, rad)) continue;
                    g_pd3dDeviceContext->IASetVertexBuffers(0, 1, &sec.solidVB, &stride, &offset);
                    g_pd3dDeviceContext->IASetIndexBuffer(sec.solidIB, DXGI_FORMAT_R32_UINT, 0);
                    g_pd3dDeviceContext->DrawIndexed(sec.solidIndexCount, 0, 0);
                    if (clipAbove < 0.5f) ++mainDrawCalls;
                }
            }
        };

        auto drawDistantWater = [&](const Mat4& vp, const Vec3& cPos) {
            if (g_LodSectors.empty() || renderDist <= completeDetailRad) return;
            Frustum fr = Frustum::Extract(vp);
            UINT stride = sizeof(VoxelVertex), offset = 0;
            for (int lod = 1; lod <= 3; ++lod) {
                if (lod == 2 && renderDist <= 18) continue;
                if (lod == 3 && renderDist <= 36) continue;
                const int span = (lod == 1 ? 4 : (lod == 2 ? 8 : 16)) * 16;
                const float rad = span * 0.78f + 16.0f;
                const Vec4& inB  = (lod == 1) ? detailBox : ((lod == 2) ? lod1BoxIn : lod2BoxIn);
                const Vec4& outB = (lod == 1) ? lod1Out   : ((lod == 2) ? lod2Out   : farOut);
                setVoxelCB(Mat4::Identity(), vp, cPos, 0.0f, inB, outB);

                for (const auto& kv : g_LodSectors) {
                    const DistantSector& sec = *kv.second;
                    if (sec.lod != lod || !sec.waterVB || !sec.waterIB || sec.waterIndexCount == 0) continue;
                    Vec3 sCenter(sec.sx * span + span * 0.5f, kWaterY, sec.sz * span + span * 0.5f);
                    if (!fr.IntersectsSphere(sCenter, rad)) continue;
                    g_pd3dDeviceContext->IASetVertexBuffers(0, 1, &sec.waterVB, &stride, &offset);
                    g_pd3dDeviceContext->IASetIndexBuffer(sec.waterIB, DXGI_FORMAT_R32_UINT, 0);
                    g_pd3dDeviceContext->DrawIndexed(sec.waterIndexCount, 0, 0);
                    ++mainDrawCalls;
                }
            }
        };

        const float clearCol[4] = {0, 0, 0, 1};
        ID3D11ShaderResourceView* nullSrvs[4]{};
        g_pd3dDeviceContext->PSSetShaderResources(0, 4, nullSrvs);
        g_pd3dDeviceContext->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);

        // PASS 0: Shadow Map Direccional Texel-Snapped
        if (g_shadowDSV) {
            D3D11_VIEWPORT svp{ 0.0f, 0.0f, static_cast<float>(g_shadowSize), static_cast<float>(g_shadowSize), 0.0f, 1.0f };
            g_pd3dDeviceContext->RSSetViewports(1, &svp);
            g_pd3dDeviceContext->OMSetRenderTargets(0, nullptr, g_shadowDSV);
            g_pd3dDeviceContext->ClearDepthStencilView(g_shadowDSV, D3D11_CLEAR_DEPTH, 1.0f, 0);
            g_pd3dDeviceContext->OMSetDepthStencilState(g_depthDefaultState, 0);
            g_pd3dDeviceContext->RSSetState(g_rasterShadow);
            drawChunks(lightViewProj, eyePos, 0.0f, true);
        }

        // PASS 1: Reflejo Planar del Agua (Early-Z Sky)
        if (!eyeUnderwater) {
            UINT rw = std::max<UINT>(1, g_ScreenWidth / 2);
            UINT rh = std::max<UINT>(1, g_ScreenHeight / 2);
            D3D11_VIEWPORT rvp{ 0.0f, 0.0f, static_cast<float>(rw), static_cast<float>(rh), 0.0f, 1.0f };
            g_pd3dDeviceContext->RSSetViewports(1, &rvp);
            g_pd3dDeviceContext->OMSetRenderTargets(1, &g_reflectRTV, g_reflectDepthDSV);
            g_pd3dDeviceContext->ClearRenderTargetView(g_reflectRTV, clearCol);
            g_pd3dDeviceContext->ClearDepthStencilView(g_reflectDepthDSV, D3D11_CLEAR_DEPTH, 1.0f, 0);

            g_pd3dDeviceContext->OMSetDepthStencilState(g_depthDefaultState, 0);
            g_pd3dDeviceContext->RSSetState(g_rasterSolid);
            drawChunks(reflViewProj, reflEye, 1.0f, false);
            drawDistantSolid(reflViewProj, reflEye, 1.0f, 2);
            drawSky(reflFwd, reflRight, reflUp, 0.5f, 0.5f, 0.0f);
        }

        // PASS 2: Escena Principal HDR + Sombras Suaves PCF
        D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(g_ScreenWidth), static_cast<float>(g_ScreenHeight), 0.0f, 1.0f };
        g_pd3dDeviceContext->RSSetViewports(1, &vp);
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_sceneRTV, g_depthStencilView);
        g_pd3dDeviceContext->ClearRenderTargetView(g_sceneRTV, clearCol);
        g_pd3dDeviceContext->ClearDepthStencilView(g_depthStencilView, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

        g_pd3dDeviceContext->PSSetShaderResources(1, 1, &g_shadowSRV);
        g_pd3dDeviceContext->PSSetSamplers(1, 1, &g_samplerShadowCmp);
        g_pd3dDeviceContext->OMSetDepthStencilState(g_depthDefaultState, 0);
        g_pd3dDeviceContext->RSSetState(g_rasterSolid);
        drawChunks(viewProj, eyePos, 0.0f, false);
        drawDistantSolid(viewProj, eyePos, 0.0f, 3);

        Vec4 sunClip = viewProj.TransformPoint(eyePos + rawSunDir * 100.0f);
        float sunVis = (sunClip.w > 0.01f) ? 1.0f : 0.0f;
        float sunU = sunVis ? ((sunClip.x / sunClip.w) * 0.5f + 0.5f) : 0.5f;
        float sunV = sunVis ? (0.5f - (sunClip.y / sunClip.w) * 0.5f) : 0.5f;
        drawSky(camFwd, camRight, camUp, sunU, sunV, sunVis);

        // PASS 3: Agua Refractiva + Reflectante + Espuma en Orillas (Depth Read-Only SRV)
        g_pd3dDeviceContext->PSSetShaderResources(0, 4, nullSrvs);
        g_pd3dDeviceContext->CopyResource(g_sceneCopyTex, g_sceneTex);
        {
            float blendFactor[4] = {0, 0, 0, 0};
            g_pd3dDeviceContext->OMSetRenderTargets(1, &g_sceneRTV, g_depthReadOnlyDSV);
            g_pd3dDeviceContext->OMSetBlendState(g_blendAlpha, blendFactor, 0xFFFFFFFF);
            g_pd3dDeviceContext->OMSetDepthStencilState(g_depthReadOnlyState, 0);
            g_pd3dDeviceContext->RSSetState(g_rasterNoCull);
            g_pd3dDeviceContext->IASetInputLayout(g_inputLayout);
            g_pd3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            g_pd3dDeviceContext->VSSetShader(g_vsVoxel, nullptr, 0);
            g_pd3dDeviceContext->VSSetConstantBuffers(0, 1, &g_voxelCB);
            g_pd3dDeviceContext->PSSetShader(g_psWater, nullptr, 0);
            g_pd3dDeviceContext->PSSetConstantBuffers(0, 1, &g_voxelCB);

            ID3D11ShaderResourceView* wSrvs[4] = { g_reflectSRV, g_shadowSRV, g_sceneCopySRV, g_depthSRV };
            ID3D11SamplerState* wSamps[3] = { g_samplerLinear, g_samplerShadowCmp, g_samplerPoint };
            g_pd3dDeviceContext->PSSetShaderResources(0, 4, wSrvs);
            g_pd3dDeviceContext->PSSetSamplers(0, 3, wSamps);
            setVoxelCB(Mat4::Identity(), viewProj, eyePos, 0.0f);

            Frustum fr = Frustum::Extract(viewProj);
            UINT stride = sizeof(VoxelVertex), offset = 0;
            for (const auto& kv : g_Chunks) {
                const Chunk& ch = *kv.second;
                if (!ch.waterVB || !ch.waterIB || ch.waterIndexCount == 0) continue;
                if (abs(ch.cx - pcx) > completeDetailRad || abs(ch.cz - pcz) > completeDetailRad) continue;
                Vec3 chCenter(ch.cx * 16.0f + 8.0f, kWaterY, ch.cz * 16.0f + 8.0f);
                if (!fr.IntersectsSphere(chCenter, 18.0f)) continue;
                g_pd3dDeviceContext->IASetVertexBuffers(0, 1, &ch.waterVB, &stride, &offset);
                g_pd3dDeviceContext->IASetIndexBuffer(ch.waterIB, DXGI_FORMAT_R32_UINT, 0);
                g_pd3dDeviceContext->DrawIndexed(ch.waterIndexCount, 0, 0);
                ++mainDrawCalls;
            }
            drawDistantWater(viewProj, eyePos);
            g_pd3dDeviceContext->PSSetShaderResources(0, 4, nullSrvs);
            g_pd3dDeviceContext->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        }

        // PASS 3.5: Partículas 3D reales de Lluvia y Nieve en GPU (2200 billboards)
        if ((rainStrength > 0.01f || snowStrength > 0.01f) && !eyeUnderwater) {
            float blendFactor[4] = {0, 0, 0, 0};
            g_pd3dDeviceContext->OMSetRenderTargets(1, &g_sceneRTV, g_depthReadOnlyDSV);
            g_pd3dDeviceContext->OMSetBlendState(g_blendAlpha, blendFactor, 0xFFFFFFFF);
            g_pd3dDeviceContext->OMSetDepthStencilState(g_depthReadOnlyState, 0);
            g_pd3dDeviceContext->RSSetState(g_rasterNoCull);
            g_pd3dDeviceContext->IASetInputLayout(nullptr);
            g_pd3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            g_pd3dDeviceContext->VSSetShader(g_vsWeather, nullptr, 0);
            g_pd3dDeviceContext->VSSetConstantBuffers(0, 1, &g_voxelCB);
            g_pd3dDeviceContext->PSSetShader(g_psWeather, nullptr, 0);
            g_pd3dDeviceContext->PSSetConstantBuffers(0, 1, &g_voxelCB);
            setVoxelCB(Mat4::Identity(), viewProj, eyePos, 0.0f, noInner, noOuter);
            g_pd3dDeviceContext->Draw(2200 * 6, 0);
            ++mainDrawCalls;
            g_pd3dDeviceContext->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        }

        // Resaltado del bloque seleccionado
        if (playing && targetHit.hit) {
            UINT stride = sizeof(VoxelVertex), offset = 0;
            g_pd3dDeviceContext->OMSetRenderTargets(1, &g_sceneRTV, g_depthReadOnlyDSV);
            g_pd3dDeviceContext->OMSetDepthStencilState(g_depthReadOnlyState, 0);
            g_pd3dDeviceContext->RSSetState(g_rasterWire);
            g_pd3dDeviceContext->IASetVertexBuffers(0, 1, &g_unitCubeVB, &stride, &offset);
            g_pd3dDeviceContext->IASetIndexBuffer(g_unitCubeIB, DXGI_FORMAT_R32_UINT, 0);
            g_pd3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
            g_pd3dDeviceContext->PSSetShader(g_psVoxel, nullptr, 0);
            Mat4 boxM = Mat4::Scaling(1.006f, 1.006f, 1.006f) * Mat4::Translation(targetHit.bx - 0.003f, targetHit.by - 0.003f, targetHit.bz - 0.003f);
            setVoxelCB(boxM, viewProj, eyePos, 0.0f);
            g_pd3dDeviceContext->DrawIndexed(24, 0, 0);
        }

        // PASS 4: Bloom HDR Quarter-Res
        {
            UINT bw = std::max<UINT>(1, g_ScreenWidth / 4);
            UINT bh = std::max<UINT>(1, g_ScreenHeight / 4);
            D3D11_VIEWPORT bvp{ 0.0f, 0.0f, static_cast<float>(bw), static_cast<float>(bh), 0.0f, 1.0f };
            g_pd3dDeviceContext->RSSetViewports(1, &bvp);
            g_pd3dDeviceContext->OMSetDepthStencilState(g_depthDisabledState, 0);
            g_pd3dDeviceContext->RSSetState(g_rasterSolid);
            g_pd3dDeviceContext->IASetInputLayout(nullptr);
            g_pd3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            g_pd3dDeviceContext->VSSetShader(g_vsScreen, nullptr, 0);
            g_pd3dDeviceContext->PSSetSamplers(0, 1, &g_samplerLinear);

            if (bloomStrength > 0.01f) {
                g_pd3dDeviceContext->OMSetRenderTargets(1, &g_bloomBrightRTV, nullptr);
                g_pd3dDeviceContext->PSSetShader(g_psBloomBright, nullptr, 0);
                g_pd3dDeviceContext->PSSetShaderResources(0, 1, &g_sceneSRV);
                g_pd3dDeviceContext->Draw(3, 0);

                g_pd3dDeviceContext->PSSetShaderResources(0, 4, nullSrvs);
                g_pd3dDeviceContext->OMSetRenderTargets(1, &g_bloomPingRTV, nullptr);
                g_pd3dDeviceContext->PSSetShader(g_psBloomBlurH, nullptr, 0);
                g_pd3dDeviceContext->PSSetShaderResources(0, 1, &g_bloomBrightSRV);
                g_pd3dDeviceContext->Draw(3, 0);

                g_pd3dDeviceContext->PSSetShaderResources(0, 4, nullSrvs);
                g_pd3dDeviceContext->OMSetRenderTargets(1, &g_bloomPongRTV, nullptr);
                g_pd3dDeviceContext->PSSetShader(g_psBloomBlurV, nullptr, 0);
                g_pd3dDeviceContext->PSSetShaderResources(0, 1, &g_bloomPingSRV);
                g_pd3dDeviceContext->Draw(3, 0);
                g_pd3dDeviceContext->PSSetShaderResources(0, 4, nullSrvs);
            } else {
                g_pd3dDeviceContext->ClearRenderTargetView(g_bloomPongRTV, clearCol);
            }
        }

        // PASS 5: Composición Final (God Rays + Bloom + Lluvia + ACES + FXAA)
        updatePostCB(camFwd, camRight, camUp, sunU, sunV, sunVis);
        g_pd3dDeviceContext->RSSetViewports(1, &vp);
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->OMSetDepthStencilState(g_depthDisabledState, 0);
        g_pd3dDeviceContext->RSSetState(g_rasterSolid);
        g_pd3dDeviceContext->IASetInputLayout(nullptr);
        g_pd3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        g_pd3dDeviceContext->VSSetShader(g_vsScreen, nullptr, 0);
        g_pd3dDeviceContext->PSSetShader(g_psPost, nullptr, 0);
        g_pd3dDeviceContext->PSSetConstantBuffers(0, 1, &g_postCB);
        {
            ID3D11ShaderResourceView* pSrvs[3] = { g_sceneSRV, g_bloomPongSRV, g_depthSRV };
            ID3D11SamplerState* pSamps[2] = { g_samplerLinear, g_samplerPoint };
            g_pd3dDeviceContext->PSSetShaderResources(0, 3, pSrvs);
            g_pd3dDeviceContext->PSSetSamplers(0, 2, pSamps);
        }
        g_pd3dDeviceContext->Draw(3, 0);
        g_pd3dDeviceContext->PSSetShaderResources(0, 4, nullSrvs);

        // PASS 6: HUD & Menú de Gráficos BSL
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
        ImGui::SetNextWindowBgAlpha(0.56f);
        ImGui::Begin("##McHUD", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs);
        ImGui::Text("VoxelCraft BSL Shaders  |  %.0f FPS  |  DrawCalls: %u", io.Framerate, mainDrawCalls);
        ImGui::Text("XYZ: %.1f / %.1f / %.1f  |  Dist: %d chunks (%dm)  |  Chunks: %zu  |  LODs: %zu",
                    playerPos.x, playerPos.y, playerPos.z, renderDist, renderDist * 16, g_Chunks.size(), g_LodSectors.size());
        if (flyMode)       ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.0f, 1.0f), "[VUELO - F]");
        else if (inWater)  ImGui::TextColored(ImVec4(0.35f, 0.90f, 1.0f, 1.0f), "[NADANDO]");
        if (torchEnabled)  { ImGui::SameLine(); ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.35f, 1.0f), "[ANTORCHA ON - L]"); }
        else               { ImGui::SameLine(); ImGui::TextColored(ImVec4(0.75f, 0.80f, 0.88f, 1.0f), "[L: Antorcha]"); }
        if (snowStrength > 0.02f) { ImGui::SameLine(); ImGui::TextColored(ImVec4(0.75f, 0.92f, 1.0f, 1.0f), "[NIEVE]"); }
        if (rainStrength > 0.02f) { ImGui::SameLine(); ImGui::TextColored(ImVec4(0.55f, 0.78f, 1.0f, 1.0f), "[LLUVIA]"); }
        ImGui::End();

        // Hotbar (9 bloques)
        const float slotSize = 46.0f * mainScale;
        const float gap = 6.0f * mainScale;
        const float barW = 9 * slotSize + 8 * gap + 16.0f * mainScale;
        const float barH = slotSize + 24.0f * mainScale;
        ImVec2 barMin(sc.x - barW * 0.5f, static_cast<float>(g_ScreenHeight) - barH - 18.0f * mainScale);
        ImVec2 barMax(barMin.x + barW, barMin.y + barH);
        bg->AddRectFilled(barMin, barMax, IM_COL32(14, 16, 22, 196), 12.0f);
        bg->AddRect(barMin, barMax, IM_COL32(255, 255, 255, 50), 12.0f, 0, 1.0f);

        for (int i = 0; i < 9; ++i) {
            ImVec2 sMin(barMin.x + 8.0f * mainScale + i * (slotSize + gap), barMin.y + 8.0f * mainScale);
            ImVec2 sMax(sMin.x + slotSize, sMin.y + slotSize);
            bool sel = (i == selectedSlot);
            bg->AddRectFilled(sMin, sMax, sel ? IM_COL32(255, 255, 255, 48) : IM_COL32(255, 255, 255, 14), 8.0f);
            bg->AddRect(sMin, sMax, sel ? IM_COL32(255, 242, 195, 240) : IM_COL32(255, 255, 255, 35), 8.0f, 0, sel ? 2.0f : 1.0f);
            bg->AddRectFilled(sMin + ImVec2(9 * mainScale, 9 * mainScale), sMax - ImVec2(9 * mainScale, 9 * mainScale), hotbarCols[i], 4.0f);
        }
        const char* selName = hotbarNames[selectedSlot];
        ImVec2 snSize = ImGui::CalcTextSize(selName);
        bg->AddText(ImVec2(sc.x - snSize.x * 0.5f, barMax.y - 16.0f * mainScale), IM_COL32(245, 248, 255, 235), selName);

        if (!playing) {
            ImGui::SetNextWindowPos(sc, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            ImGui::SetNextWindowSize(ImVec2(530 * mainScale, 615 * mainScale), ImGuiCond_Always);
            ImGui::SetNextWindowBgAlpha(0.84f);
            if (ImGui::Begin("##McMenu", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar)) {
                ImGui::Text("VOXELCRAFT SHADERS ULTRA (SEUS / BSL STYLE)");
                ImGui::Separator();
                ImGui::BulletText("W A S D : Caminar/Nadar | F : Volar | L : Antorcha");
                ImGui::BulletText("1-9 / Rueda : Bloques (incluye Linterna y Tablas)");
                ImGui::BulletText("Clic Izq/Der : Romper/Poner | ESC : Menu");
                ImGui::Separator();
                ImGui::Text("Presets:");
                ImGui::SameLine();
                if (ImGui::SmallButton("Atardecer")) { timeOfDay = 0.272f; godRayStrength = 0.78f; bloomStrength = 0.42f; rainStrength = 0.0f;  snowStrength = 0.0f;  torchEnabled = false; }
                ImGui::SameLine();
                if (ImGui::SmallButton("Manana"))    { timeOfDay = 0.325f; godRayStrength = 0.60f; bloomStrength = 0.34f; rainStrength = 0.0f;  snowStrength = 0.0f;  torchEnabled = false; }
                ImGui::SameLine();
                if (ImGui::SmallButton("Alpino"))    { timeOfDay = 0.480f; godRayStrength = 0.35f; bloomStrength = 0.26f; rainStrength = 0.0f;  snowStrength = 0.0f;  torchEnabled = false; }
                ImGui::SameLine();
                if (ImGui::SmallButton("Noche"))     { timeOfDay = 0.020f; godRayStrength = 0.25f; bloomStrength = 0.52f; rainStrength = 0.0f;  snowStrength = 0.0f;  torchEnabled = true;  }
                ImGui::SameLine();
                if (ImGui::SmallButton("Tormenta"))  { timeOfDay = 0.350f; godRayStrength = 0.30f; bloomStrength = 0.38f; rainStrength = 0.85f; snowStrength = 0.0f;  torchEnabled = false; }
                ImGui::SameLine();
                if (ImGui::SmallButton("Nevado"))    { timeOfDay = 0.275f; godRayStrength = 0.82f; bloomStrength = 0.48f; rainStrength = 0.0f;  snowStrength = 0.90f; torchEnabled = false; }
                ImGui::SliderFloat("Hora 24h (0.27=Ocaso, 0.50=Dia, 0=Noche)", &timeOfDay, 0.0f, 1.0f, "%.3f");
                ImGui::Checkbox("Ciclo Dia/Noche Automatico", &autoDayCycle);
                ImGui::SameLine();
                ImGui::Checkbox("Antorcha [L]", &torchEnabled);
                const char* shNames[] = { "Medio (1024px)", "Alto (2048px PCF 3x3)", "Ultra (4096px PCF 3x3)" };
                if (ImGui::Combo("Calidad Sombras", &shadowQuality, shNames, 3)) {
                    const int sizes[3] = { 1024, 2048, 4096 };
                    RebuildShadowMap(sizes[shadowQuality]);
                }
                ImGui::SliderInt("Distancia Chunks (hasta 64 = 1km)", &renderDist, 4, 64);
                ImGui::Text("Rapido:");
                ImGui::SameLine(); if (ImGui::SmallButton("8"))        renderDist = 8;
                ImGui::SameLine(); if (ImGui::SmallButton("16"))       renderDist = 16;
                ImGui::SameLine(); if (ImGui::SmallButton("24"))       renderDist = 24;
                ImGui::SameLine(); if (ImGui::SmallButton("32"))       renderDist = 32;
                ImGui::SameLine(); if (ImGui::SmallButton("48"))       renderDist = 48;
                ImGui::SameLine(); if (ImGui::SmallButton("64 (1km)")) renderDist = 64;
                ImGui::SliderFloat("Bloom HDR", &bloomStrength, 0.0f, 1.25f, "%.2f");
                ImGui::SliderFloat("God Rays", &godRayStrength, 0.0f, 1.8f, "%.2f");
                ImGui::SliderFloat("Intensidad Lluvia", &rainStrength, 0.0f, 1.0f, "%.2f");
                ImGui::SliderFloat("Intensidad Nieve", &snowStrength, 0.0f, 1.0f, "%.2f");
                ImGui::Checkbox("Nubes Volumetricas 3D", &volClouds);
                ImGui::SameLine();
                ImGui::Checkbox("FXAA Anti-Aliasing", &enableFXAA);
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
        ++frameCount;
        if (frameCount == 1) {
            McLog("Frame 1 rendered cleanly (chunks=%zu, lodSectors=%zu, renderDist=%d, drawCalls=%u, shadow=%dx%d, occluded=%d)",
                  g_Chunks.size(), g_LodSectors.size(), renderDist, mainDrawCalls, g_shadowSize, g_shadowSize, g_SwapChainOccluded ? 1 : 0);
        }
        if (frameCount == 10) {
            McLog("Smoke telemetry: 10 frames rendered (fps=%.1f, chunks=%zu, lodSectors=%zu, renderDist=%d, drawCalls=%u, shadow=%dx%d)",
                  io.Framerate, g_Chunks.size(), g_LodSectors.size(), renderDist, mainDrawCalls, g_shadowSize, g_shadowSize);
        }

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

    McLog("Session ended cleanly after %llu frames.", static_cast<unsigned long long>(frameCount));
    if (frameTimer) CloseHandle(frameTimer);

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupDeviceD3D();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    McLog("=== VoxelCraft Shutdown Cleanly ===");
    if (g_mcLogFile) { fclose(g_mcLogFile); g_mcLogFile = nullptr; }
    return 0;
}
