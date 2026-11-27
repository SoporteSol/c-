#include "common.hlsli"

Texture2DArray<float>  gShadowMap : register(t4);
SamplerComparisonState gShadowCmp : register(s3);

struct VSInWater {
    float3 pos     : POSITION;
    float3 normal  : NORMAL;
    float4 tangent : TANGENT;
    float2 uv      : TEXCOORD0;
    float4 color   : COLOR0;
    uint4  joints  : BLENDINDICES0;
    float4 weights : BLENDWEIGHT0;
};

struct VSOutWater {
    float4 clipPos  : SV_Position;
    float3 worldPos : TEXCOORD0;
    float  viewZ    : TEXCOORD1;
};

struct PSOutWater {
    float4 hdrColor        : SV_Target0;
    float4 viewNormalRough : SV_Target1;
};

VSOutWater VS_Water(VSInWater v) {
    float t = gCamPos.w;
    float3 p = mul(float4(v.pos, 1.0), gWorld).xyz;
    p.y += sin(p.x * 0.14 + t * 1.65) * 0.07 + cos(p.z * 0.16 - t * 1.35) * 0.06;

    VSOutWater o;
    o.clipPos  = mul(float4(p, 1.0), gViewProj);
    o.worldPos = p;
    o.viewZ    = mul(float4(p, 1.0), gView).z;
    return o;
}

PSOutWater PS_Water(VSOutWater inp) {
    float t = gCamPos.w;
    float2 xz = inp.worldPos.xz;

    // Multi-octave wave normal perturbation
    float eps = 0.35;
    float h0 = Fbm2D(xz * 0.28 + float2(t * 0.32, t * 0.19)) * 0.65
             + Fbm2D(xz * 0.92 - float2(t * 0.55, -t * 0.28)) * 0.35;
    float hx = Fbm2D((xz + float2(eps, 0.0)) * 0.28 + float2(t * 0.32, t * 0.19)) * 0.65
             + Fbm2D((xz + float2(eps, 0.0)) * 0.92 - float2(t * 0.55, -t * 0.28)) * 0.35;
    float hz = Fbm2D((xz + float2(0.0, eps)) * 0.28 + float2(t * 0.32, t * 0.19)) * 0.65
             + Fbm2D((xz + float2(0.0, eps)) * 0.92 - float2(t * 0.55, -t * 0.28)) * 0.35;

    float3 N = normalize(float3((h0 - hx) * 1.15, 1.0, (h0 - hz) * 1.15));
    float3 V = normalize(gCamPos.xyz - inp.worldPos);
    float3 L = normalize(gSunDir.xyz);
    float3 R = reflect(-V, N);
    R.y = abs(R.y) * 0.85 + 0.02;

    float NdotV = saturate(dot(N, V));
    float fresnel = 0.02 + 0.98 * pow(1.0 - NdotV, 5.0);

    float3 refl = EvaluateSkyColor(R, 0.06);

    float shadow = SampleCascadedShadow(gShadowMap, gShadowCmp, inp.worldPos, float3(0, 1, 0), inp.viewZ);
    float3 deepCol = lerp(float3(0.015, 0.065, 0.095), float3(0.008, 0.025, 0.045), gSkyZenith.w);
    float3 shallowCol = lerp(float3(0.03, 0.16, 0.20), float3(0.02, 0.06, 0.09), gSkyZenith.w);
    float3 waterBase = lerp(shallowCol, deepCol, saturate(length(xz) / 650.0)) * (0.45 + 0.55 * shadow);

    // Sun glints on ocean waves
    float3 H = normalize(V + L);
    float spec = pow(saturate(dot(N, H)), 260.0) * shadow * 3.8;
    float3 hdr = lerp(waterBase, refl, fresnel * 0.92) + gSunColor.rgb * spec;

    hdr = ApplyAerialFog(hdr, inp.worldPos);

    float3 viewN = normalize(mul(float4(N, 0.0), gView).xyz);
    PSOutWater o;
    o.hdrColor = float4(max(hdr, 0.0), 1.0);
    o.viewNormalRough = float4(viewN * 0.5 + 0.5, 0.06);
    return o;
}
