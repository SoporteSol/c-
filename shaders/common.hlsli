#ifndef ENGINE_COMMON_HLSLI
#define ENGINE_COMMON_HLSLI

static const float PI = 3.14159265f;

// Feature flags in gRenderFlags.x
static const uint RF_NORMAL_MAPS = (1u << 0);
static const uint RF_IBL         = (1u << 1);
static const uint RF_BLOOM       = (1u << 2);
static const uint RF_FXAA        = (1u << 3);
static const uint RF_VOLUMETRIC  = (1u << 4);

// Material flags in gMatFlags.x
static const uint MAT_HAS_ALBEDO_TEX    = (1u << 0);
static const uint MAT_HAS_NORMAL_TEX    = (1u << 1);
static const uint MAT_HAS_ORM_TEX       = (1u << 2);
static const uint MAT_HAS_EMISSIVE_TEX  = (1u << 3);
static const uint MAT_CAR_PAINT         = (1u << 4);
static const uint MAT_GLASS             = (1u << 5);
static const uint MAT_WET_ASPHALT       = (1u << 6);
static const uint MAT_BUILDING_EMISSIVE = (1u << 7);
static const uint MAT_SKINNED           = (1u << 8);
static const uint MAT_GLASS_FACADE      = (1u << 9);
static const uint MAT_NEON_EMISSIVE     = (1u << 10);

cbuffer FrameCB : register(b0) {
    float4x4 gView;
    float4x4 gProj;
    float4x4 gViewProj;
    float4x4 gInvViewProj;
    float4x4 gInvProj;
    float4x4 gCascadeVP[3];
    float4   gCamPos;         // xyz = eye, w = timeSec
    float4   gSunDir;         // xyz = dir to sun, w = roadWetness
    float4   gSunColor;       // rgb = sun radiance, w = exposure
    float4   gSkyZenith;      // rgb = zenith color, w = nightFactor
    float4   gSkyHorizon;     // rgb = horizon color, w = fogDensity
    float4   gCascadeSplits;  // xyz = cascade far depths (viewZ), w = 1.0 / shadowMapRes
    float4   gScreenParams;   // x = renderW, y = renderH, z = 1/renderW, w = 1/renderH
    float4   gFogParams;      // x = drawDist, y = bloomIntensity, z = waterLevel, w = sunIntensity
    uint4    gRenderFlags;    // x = featureFlags, y = cascadeCount, z = pcfQuality, w = ssaoQuality
    float4   gHeadlightPos;   // xyz = world pos, w = intensity 0..1
    float4   gHeadlightDir;   // xyz = normalized fwd, w = strobe/timeSec
    float4   gPoliceLightPos; // xyz = nearest police roof world pos, w = activeIntensity 0..1
};

cbuffer ObjectCB : register(b1) {
    float4x4 gWorld;
    float4x4 gWorldInvTrans;
    float4   gBaseColorTint;
    float4   gEmissiveTint; // rgb, w = boost
    float4   gPbrParams;    // x = metallic, y = roughness, z = clearcoat, w = aoStrength
    uint4    gMatFlags;     // x = material bitmask
};

cbuffer BonesCB : register(b2) {
    float4x4 gBones[96];
};

float Hash21(float2 p) {
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return frac(p.x * p.y);
}

float ValueNoise2D(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = Hash21(i);
    float b = Hash21(i + float2(1.0, 0.0));
    float c = Hash21(i + float2(0.0, 1.0));
    float d = Hash21(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float Fbm2D(float2 p) {
    float v = 0.0;
    float a = 0.5;
    [unroll]
    for (int i = 0; i < 4; ++i) {
        v += a * ValueNoise2D(p);
        p = p * 2.03 + float2(17.1, 31.7);
        a *= 0.5;
    }
    return v;
}

float DistributionGGX(float NdotH, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float d = (NdotH * NdotH) * (a2 - 1.0) + 1.0;
    return a2 / max(PI * d * d, 1e-5);
}

float GeometrySchlickGGX(float NdotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) * 0.125;
    return NdotV / max(NdotV * (1.0 - k) + k, 1e-5);
}

float GeometrySmith(float NdotV, float NdotL, float roughness) {
    return GeometrySchlickGGX(NdotV, roughness) * GeometrySchlickGGX(NdotL, roughness);
}

float3 FresnelSchlick(float cosTheta, float3 F0) {
    return F0 + (1.0 - F0) * pow(saturate(1.0 - cosTheta), 5.0);
}

float3 FresnelSchlickRoughness(float cosTheta, float3 F0, float roughness) {
    float3 maxF = max((float3)(1.0 - roughness), F0);
    return F0 + (maxF - F0) * pow(saturate(1.0 - cosTheta), 5.0);
}

float3 EvaluateSkyColor(float3 dir, float roughness) {
    dir = normalize(dir);
    float3 L = normalize(gSunDir.xyz);
    float night = gSkyZenith.w;
    float up = saturate(dir.y);
    float3 sky = lerp(gSkyHorizon.rgb, gSkyZenith.rgb, pow(up, 0.44));

    // Warm horizon glow band
    float horizonBand = exp(-abs(dir.y) * 8.0);
    sky = lerp(sky, gSkyHorizon.rgb * 1.22, horizonBand * (1.0 - roughness * 0.55));

    // Sun specular / Mie halo + sharp solar glare streak
    float sunDot = saturate(dot(dir, L));
    float focusExp = lerp(220.0, 4.0, roughness * roughness);
    float sunGlow = pow(sunDot, focusExp) * lerp(3.2, 0.30, roughness)
                  + pow(sunDot, 16.0) * 0.25 * (1.0 - roughness);
    sky += gSunColor.rgb * sunGlow;

    // Animated sunlit sky clouds in glossy glass/car/water reflections
    if (roughness < 0.58 && dir.y > 0.015) {
        float2 cloudUV = dir.xz / (dir.y + 0.16) * 1.35 + float2(gCamPos.w * 0.012, gCamPos.w * 0.005);
        float c = Fbm2D(cloudUV);
        float cloudAlpha = smoothstep(0.47, 0.74, c) * smoothstep(0.015, 0.14, dir.y) * (1.0 - roughness * 0.85);
        float sunsetMask = saturate(1.0 - abs(L.y - 0.18) * 3.0) * (1.0 - night);
        float3 cloudLit = lerp(gSkyHorizon.rgb * 1.25, float3(1.38, 0.94, 0.64), pow(sunDot, 3.0) * 0.7 + sunsetMask * 0.25);
        float3 cloudShadow = lerp(float3(0.24, 0.28, 0.46), float3(0.05, 0.06, 0.11), night);
        float3 cloudCol = lerp(cloudShadow, cloudLit, saturate(0.40 + 0.60 * pow(sunDot, 0.8)) * (1.0 - night * 0.74));
        sky = lerp(sky, cloudCol, cloudAlpha * 0.85);
    }

    // Ground / avenue reflection when ray points downward
    if (dir.y < 0.0) {
        float down = saturate(-dir.y * 2.4);
        float2 gCell = float2(floor(atan2(dir.z, dir.x) * 36.0), floor(-dir.y * 20.0));
        float lampGlint = step(0.84, Hash21(gCell)) * (1.0 - roughness * 2.0);
        float3 glintCol = (Hash21(gCell + 4.3) > 0.45) ? float3(1.15, 0.72, 0.32) : float3(0.28, 0.88, 1.15);
        float3 groundCol = lerp(float3(0.035, 0.042, 0.068), gSkyHorizon.rgb * 0.22, 0.30) + glintCol * max(lampGlint, 0.0) * 0.42;
        sky = lerp(sky, groundCol, down);
    }

    // Dense 360-degree two-layer coastal city skyline reflection with glass catchlights, warm windows & neon crowns
    if (roughness < 0.46 && dir.y > -0.14 && dir.y < 0.36) {
        float angle = atan2(dir.z, dir.x);
        float crisp = saturate(1.0 - roughness * 2.1);

        // Background tall skyline silhouette
        float secA = floor(angle * 20.0);
        float hA = Hash21(float2(secA, 1.7));
        float topA = lerp(0.06, 0.32, hA * hA);
        float maskA = step(0.16, Hash21(float2(secA, 3.1))) * step(dir.y, topA) * smoothstep(-0.10, -0.01, dir.y);

        // Foreground midrise towers
        float secB = floor((angle + 0.31) * 32.0);
        float hB = Hash21(float2(secB, 5.3));
        float topB = lerp(0.04, 0.23, hB);
        float maskB = step(0.30, Hash21(float2(secB, 7.9))) * step(dir.y, topB) * smoothstep(-0.12, -0.02, dir.y);

        float useB = maskB;
        float towerMask = max(maskA, maskB);
        if (towerMask > 0.01) {
            float useSec = lerp(secA, secB, useB);
            float useTop = lerp(topA, topB, useB);
            float2 winCell = float2(floor(angle * lerp(110.0, 160.0, useB)), floor(dir.y * 85.0));
            float winHash = Hash21(winCell + useSec * 0.13);
            float winGrid = step(0.22, frac(angle * lerp(110.0, 160.0, useB))) * step(0.28, frac(dir.y * 85.0));

            float3 facadeDark = lerp(float3(0.055, 0.075, 0.12), gSkyHorizon.rgb * 0.24, 0.42 * (1.0 - night));
            float facadeSheen = step(0.65, Hash21(float2(useSec, 11.1))) * 0.28 * (1.0 - night * 0.65);
            facadeDark += gSkyHorizon.rgb * facadeSheen;

            float winLit = step(lerp(0.62, 0.36, night), winHash) * winGrid;
            float3 winTint = (winHash > 0.82) ? float3(0.55, 0.92, 1.25) : float3(1.25, 0.85, 0.42);
            float3 towerCol = facadeDark + winTint * winLit * lerp(0.55, 1.35, night);

            // Neon crown accents on select towers
            float crownBand = step(abs(dir.y - (useTop - 0.010)), 0.007) * step(0.58, Hash21(float2(useSec, 19.4)));
            float nPick = Hash21(float2(useSec, 23.8));
            float3 neonC = (nPick < 0.35) ? float3(0.25, 1.25, 1.65) : ((nPick < 0.70) ? float3(1.55, 0.32, 0.95) : float3(1.55, 0.95, 0.28));
            towerCol += neonC * crownBand * lerp(0.55, 1.25, night);

            sky = lerp(sky, towerCol, towerMask * crisp * 0.88);
        }
    }

    return sky;
}

float SampleCascadedShadow(
    Texture2DArray<float> shadowMap,
    SamplerComparisonState cmpSamp,
    float3 worldPos,
    float3 worldNormal,
    float viewZ)
{
    uint count = gRenderFlags.y;
    if (count == 0) return 1.0;

    uint cIdx = 0;
    if (viewZ > gCascadeSplits.x && count > 1) cIdx = 1;
    if (viewZ > gCascadeSplits.y && count > 2) cIdx = 2;

    float maxShadowDist = (count == 1) ? gCascadeSplits.x : ((count == 2) ? gCascadeSplits.y : gCascadeSplits.z);
    if (viewZ > maxShadowDist) return 1.0;

    float normalBias = (0.04 + 0.05 * cIdx);
    float3 biasedPos = worldPos + worldNormal * normalBias;
    float4 shadowClip = mul(float4(biasedPos, 1.0), gCascadeVP[cIdx]);
    if (shadowClip.w <= 1e-5) return 1.0;

    float3 ndc = shadowClip.xyz / shadowClip.w;
    float2 uv = float2(ndc.x * 0.5 + 0.5, -ndc.y * 0.5 + 0.5);
    if (uv.x < 0.002 || uv.x > 0.998 || uv.y < 0.002 || uv.y > 0.998 || ndc.z < 0.0 || ndc.z > 1.0) {
        return 1.0;
    }

    float cmpDepth = ndc.z - (0.00045 + 0.00035 * cIdx);
    float texel = gCascadeSplits.w;
    uint pcf = gRenderFlags.z;
    float shadow = 0.0;

    if (pcf == 0) {
        shadow = shadowMap.SampleCmpLevelZero(cmpSamp, float3(uv, (float)cIdx), cmpDepth);
    } else if (pcf == 1) {
        float2 o = float2(texel * 0.85, texel * 0.85);
        shadow += shadowMap.SampleCmpLevelZero(cmpSamp, float3(uv + float2(-o.x, -o.y), (float)cIdx), cmpDepth);
        shadow += shadowMap.SampleCmpLevelZero(cmpSamp, float3(uv + float2( o.x, -o.y), (float)cIdx), cmpDepth);
        shadow += shadowMap.SampleCmpLevelZero(cmpSamp, float3(uv + float2(-o.x,  o.y), (float)cIdx), cmpDepth);
        shadow += shadowMap.SampleCmpLevelZero(cmpSamp, float3(uv + float2( o.x,  o.y), (float)cIdx), cmpDepth);
        shadow *= 0.25;
    } else {
        [unroll]
        for (int dy = -1; dy <= 1; ++dy) {
            [unroll]
            for (int dx = -1; dx <= 1; ++dx) {
                shadow += shadowMap.SampleCmpLevelZero(cmpSamp, float3(uv + float2(dx, dy) * texel * 1.15, (float)cIdx), cmpDepth);
            }
        }
        shadow /= 9.0;
    }

    float fade = smoothstep(maxShadowDist * 0.85, maxShadowDist, viewZ);
    return lerp(shadow, 1.0, fade);
}

float3 ApplyAerialFog(float3 color, float3 worldPos) {
    float3 toCam = worldPos - gCamPos.xyz;
    float dist = length(toCam);
    float3 dir = toCam / max(dist, 1e-4);

    float fogRange = max(gFogParams.x, 300.0);
    float distFactor = saturate((dist - 55.0) / (fogRange * 1.35));
    float expFog = 1.0 - exp(-dist * gSkyHorizon.w);
    float fog = saturate(max(distFactor * distFactor * 0.72, expFog * 0.48));

    float sunDot = saturate(dot(dir, normalize(gSunDir.xyz)));
    float3 fogCol = lerp(gSkyHorizon.rgb * 0.92, gSunColor.rgb * 0.82, pow(sunDot, 6.0) * 0.42);
    return lerp(color, fogCol, fog);
}

#endif