#include "common.hlsli"

struct VSOutSky {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

VSOutSky VS_Sky(uint vid : SV_VertexID) {
    VSOutSky o;
    float2 p = float2((vid == 1) ? 3.0 : -1.0, (vid == 2) ? -3.0 : 1.0);
    o.pos = float4(p, 1.0, 1.0);
    o.uv  = p * float2(0.5, -0.5) + 0.5;
    return o;
}

float4 PS_Sky(VSOutSky inp) : SV_Target0 {
    float2 ndc = inp.uv * float2(2.0, -2.0) + float2(-1.0, 1.0);
    float4 farClip = float4(ndc, 1.0, 1.0);
    float4 worldFar = mul(farClip, gInvViewProj);
    worldFar.xyz /= max(worldFar.w, 1e-5);
    float3 dir = normalize(worldFar.xyz - gCamPos.xyz);

    float3 L = normalize(gSunDir.xyz);
    float night = gSkyZenith.w;
    float up = saturate(dir.y);

    // Atmospheric Rayleigh + warm horizon glow
    float3 sky = lerp(gSkyHorizon.rgb, gSkyZenith.rgb, pow(up, 0.42));
    float horizonBloom = exp(-abs(dir.y) * 7.0);
    sky += gSkyHorizon.rgb * horizonBloom * 0.28;

    // Mie forward scattering + solar disc
    float sunDot = saturate(dot(dir, L));
    float mie = pow(sunDot, 12.0) * 0.42 + pow(sunDot, 96.0) * 1.15;
    sky += gSunColor.rgb * mie * (1.0 - night * 0.85);
    float sunDisc = smoothstep(0.99945, 0.99982, sunDot);
    sky += gSunColor.rgb * sunDisc * 12.0 * (1.0 - night * 0.95);

    // Subtle procedural stars at night
    if (night > 0.15 && dir.y > 0.05) {
        float2 starGrid = floor(dir.xz / max(dir.y + 0.25, 0.1) * 190.0);
        float s = Hash21(starGrid);
        if (s > 0.994) {
            float twinkle = 0.65 + 0.35 * sin(gCamPos.w * 2.5 + s * 100.0);
            sky += float3(0.85, 0.90, 1.0) * (night * 0.9 * twinkle * saturate(dir.y * 2.5));
        }
    }

    // Two-layer sunset-lit billowy cumulus + high wispy streaks matching EvaluateSkyColor
    if (dir.y > 0.012) {
        float2 cloudUV1 = dir.xz / (dir.y + 0.16) * 1.35 + float2(gCamPos.w * 0.012, gCamPos.w * 0.005);
        float2 cloudUV2 = dir.xz / (dir.y + 0.24) * 2.80 + float2(-gCamPos.w * 0.018, gCamPos.w * 0.009);
        float c1 = Fbm2D(cloudUV1);
        float c2 = Fbm2D(cloudUV2 + 11.3);
        float cloudAlpha = saturate(smoothstep(0.47, 0.74, c1) * 0.78 + smoothstep(0.55, 0.80, c2) * 0.42)
                         * smoothstep(0.012, 0.13, dir.y);
        float sunsetMask = saturate(1.0 - abs(L.y - 0.18) * 3.0) * (1.0 - night);
        float3 cloudLit = lerp(gSkyHorizon.rgb * 1.24, float3(1.36, 0.92, 0.62), pow(sunDot, 3.0) * 0.70 + sunsetMask * 0.25);
        float3 cloudShadow = lerp(float3(0.24, 0.28, 0.46), float3(0.05, 0.06, 0.11), night);
        float3 cloudCol = lerp(cloudShadow, cloudLit, saturate(0.38 + 0.62 * pow(sunDot, 0.8)) * (1.0 - night * 0.75));
        sky = lerp(sky, cloudCol, cloudAlpha * 0.82);
    }

    return float4(max(sky, 0.0), 1.0);
}