#include "common.hlsli"

Texture2D<float4>     gAlbedoTex   : register(t0);
Texture2D<float4>     gNormalTex   : register(t1);
Texture2D<float4>     gOrmTex      : register(t2);
Texture2D<float4>     gEmissiveTex : register(t3);
Texture2DArray<float> gShadowMap   : register(t4);

SamplerState           gWrapSamp   : register(s0);
SamplerState           gClampSamp  : register(s1);
SamplerComparisonState gShadowCmp  : register(s3);

struct VSIn {
    float3 pos     : POSITION;
    float3 normal  : NORMAL;
    float4 tangent : TANGENT;
    float2 uv      : TEXCOORD0;
    float4 color   : COLOR0;
    uint4  joints  : BLENDINDICES0;
    float4 weights : BLENDWEIGHT0;
};

struct VSOut {
    float4 clipPos   : SV_Position;
    float3 worldPos  : TEXCOORD0;
    float3 worldNorm : TEXCOORD1;
    float4 worldTang : TEXCOORD2;
    float2 uv        : TEXCOORD3;
    float4 vertCol   : COLOR0;
    float  viewZ     : TEXCOORD4;
};

struct PSOut {
    float4 hdrColor        : SV_Target0;
    float4 viewNormalRough : SV_Target1;
};

VSOut VS_Main(VSIn v) {
    float3 localPos  = v.pos;
    float3 localNorm = v.normal;
    float3 localTang = v.tangent.xyz;

    if (gMatFlags.x & MAT_SKINNED) {
        float wSum = v.weights.x + v.weights.y + v.weights.z + v.weights.w;
        if (wSum > 0.001) {
            float4 p4 = float4(localPos, 1.0);
            float3 sp = 0.0;
            float3 sn = 0.0;
            float3 st = 0.0;
            [unroll]
            for (int i = 0; i < 4; ++i) {
                float w = v.weights[i];
                if (w > 0.0001) {
                    float4x4 bm = gBones[min(v.joints[i], 95u)];
                    sp += mul(p4, bm).xyz * w;
                    sn += mul(float4(localNorm, 0.0), bm).xyz * w;
                    st += mul(float4(localTang, 0.0), bm).xyz * w;
                }
            }
            float invW = 1.0 / wSum;
            localPos  = sp * invW;
            localNorm = normalize(sn * invW);
            localTang = normalize(st * invW);
        }
    }

    float4 wp = mul(float4(localPos, 1.0), gWorld);
    float3 wn = normalize(mul(float4(localNorm, 0.0), gWorldInvTrans).xyz);
    float3 wt = normalize(mul(float4(localTang, 0.0), gWorld).xyz);

    VSOut o;
    o.clipPos   = mul(wp, gViewProj);
    o.worldPos  = wp.xyz;
    o.worldNorm = wn;
    o.worldTang = float4(wt, v.tangent.w < 0.0 ? -1.0 : 1.0);
    o.uv        = v.uv;
    o.vertCol   = v.color;
    o.viewZ     = mul(wp, gView).z;
    return o;
}

float3 ComputeInteriorParallax(
    float2 uv,
    float3 worldPos,
    float3 V,
    float3 T_geom,
    float3 B_geom,
    float3 N_geom,
    float  nightFactor)
{
    float2 roomGrid = float2(4.0, 6.0);
    float2 uvCell   = frac(uv * roomGrid);
    float2 roomId   = floor(uv * roomGrid) + floor(worldPos.xz * 0.043);
    float  roomRand = Hash21(roomId);
    float  roomType = Hash21(roomId + 17.3);

    // Ray from eye into window transformed into room coordinates (+u = T, +v = -B downward, +depth = -N inward)
    float3 I = -V;
    float3 rd = float3(dot(I, T_geom), dot(I, -B_geom), dot(I, -N_geom));
    float roomDepth = 0.85;

    float tx = (rd.x >= 0.0) ? ((1.0 - uvCell.x) / max(rd.x, 1e-4)) : ((-uvCell.x) / min(rd.x, -1e-4));
    float ty = (rd.y >= 0.0) ? ((1.0 - uvCell.y) / max(rd.y, 1e-4)) : ((-uvCell.y) / min(rd.y, -1e-4));
    float tz = roomDepth / max(rd.z, 0.06);
    float tHit = min(tz, min(tx, ty));
    float3 hitP = saturate(float3(uvCell, 0.0) + rd * tHit);

    float3 warmOffice = float3(1.15, 0.84, 0.48);
    float3 coolOffice = float3(0.66, 0.88, 1.15);
    float3 dimRoom    = float3(0.14, 0.17, 0.22);
    float  litChance  = lerp(0.45, 0.72, nightFactor);
    bool   isLit      = (roomRand > (1.0 - litChance));
    float3 roomLight  = isLit ? lerp(warmOffice, coolOffice, step(0.68, roomType)) : dimRoom;
    float  intensity  = isLit ? lerp(0.55, 1.25, nightFactor) : lerp(0.32, 0.14, nightFactor);

    float3 interior = roomLight * 0.24 * intensity;

    // Ceiling fluorescent light panels (hitP.y near 0 since v increases downward)
    if (hitP.y < 0.04) {
        float lightStrip = step(abs(hitP.x - 0.5), 0.26) * step(0.16, hitP.z) * step(hitP.z, 0.72);
        interior = roomLight * lerp(0.35, 1.95, lightStrip) * intensity;
    } else if (hitP.y > 0.96) {
        // Dark carpet / office floor
        interior = roomLight * 0.09 * intensity;
    } else if (hitP.z > 0.80) {
        // Back wall with framed screen / partition silhouette
        float grad = 1.0 - hitP.y * 0.45;
        float wallPanel = step(0.22, frac(hitP.x * 3.0)) * step(0.25, hitP.y) * step(hitP.y, 0.78);
        interior = roomLight * grad * lerp(0.34, 0.22, wallPanel) * intensity;
    } else {
        // Side walls with depth falloff
        float depthShade = saturate(1.0 - hitP.z * 0.55);
        interior = roomLight * 0.26 * depthShade * intensity;
    }

    // Subtle venetian blinds at top of window panes on select rooms
    if (roomType > 0.52 && uvCell.y < 0.34) {
        float slats = 0.65 + 0.35 * sin(uvCell.y * 95.0);
        interior = lerp(interior, roomLight * 0.42 * slats * intensity, 0.65);
    }

    return interior;
}

float3 EvaluatePointOrSpotLight(
    float3 lightPos,
    float3 lightCol,
    float  range,
    float  spotMask,
    float3 worldPos,
    float3 N,
    float3 V,
    float3 albedo,
    float3 F0,
    float  roughness,
    float  metallic)
{
    float3 toL = lightPos - worldPos;
    float d2 = dot(toL, toL);
    if (d2 >= range * range || d2 < 1e-4) return 0.0;
    float dist = sqrt(d2);
    float3 L = toL / dist;

    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 0.0 && spotMask <= 0.0) return 0.0;

    float falloff = saturate(1.0 - dist / range);
    float atten = (falloff * falloff) / (1.0 + 0.045 * dist + 0.008 * d2) * spotMask;

    float NdotV = max(dot(N, V), 1e-4);
    float3 H = normalize(V + L);
    float NdotH = max(dot(N, H), 0.0);
    float VdotH = max(dot(V, H), 0.0);

    float D = DistributionGGX(NdotH, max(roughness, 0.06));
    float G = GeometrySmith(NdotV, max(NdotL, 0.01), max(roughness, 0.06));
    float3 F = FresnelSchlick(VdotH, F0);
    float3 spec = (D * G * F) / max(4.0 * NdotV * max(NdotL, 0.05), 1e-4);
    float3 diff = (1.0 - F) * (1.0 - metallic) * albedo / PI;

    return (diff + spec * 1.35) * lightCol * max(NdotL, 0.0) * atten;
}

PSOut PS_Main(VSOut inp) {
    float4 albedoSample = gAlbedoTex.Sample(gWrapSamp, inp.uv);
    float3 baseLinear = pow(max(albedoSample.rgb, 1e-4), 2.2);
    float  alpha      = albedoSample.a * inp.vertCol.a * gBaseColorTint.a;

    if (!(gMatFlags.x & MAT_HAS_ALBEDO_TEX)) {
        baseLinear = float3(1.0, 1.0, 1.0);
    }

    float3 tintLinear = pow(max(gBaseColorTint.rgb * inp.vertCol.rgb, 1e-4), 2.2);
    float3 albedo = baseLinear * tintLinear;

    float3 N_geom = normalize(inp.worldNorm);
    float3 T_geom = inp.worldTang.xyz - N_geom * dot(N_geom, inp.worldTang.xyz);
    bool   hasTang = (dot(T_geom, T_geom) > 1e-6);
    T_geom = hasTang ? normalize(T_geom) : normalize(abs(N_geom.y) < 0.99 ? cross(float3(0, 1, 0), N_geom) : cross(float3(1, 0, 0), N_geom));
    float3 B_geom = cross(N_geom, T_geom) * (inp.worldTang.w < 0.0 ? -1.0 : 1.0);

    float3 N = N_geom;
    if ((gRenderFlags.x & RF_NORMAL_MAPS) && (gMatFlags.x & MAT_HAS_NORMAL_TEX) && hasTang) {
        float3 nSample = gNormalTex.Sample(gWrapSamp, inp.uv).xyz * 2.0 - 1.0;
        N = normalize(T_geom * nSample.x + B_geom * nSample.y + N_geom * nSample.z);
    }

    float ao = 1.0;
    float roughness = gPbrParams.y;
    float metallic  = gPbrParams.x;
    float4 ormSample = float4(1.0, roughness, metallic, 1.0);
    if (gMatFlags.x & MAT_HAS_ORM_TEX) {
        ormSample = gOrmTex.Sample(gWrapSamp, inp.uv);
        ao        = lerp(1.0, ormSample.r, gPbrParams.w);
        roughness = saturate(ormSample.g * max(gPbrParams.y, 0.25));
        metallic  = saturate(ormSample.b * max(gPbrParams.x, 1.0));
    }

    float clearcoat = gPbrParams.z;
    float wetness = gSunDir.w;

    // Wet asphalt with smooth broad organic mirror puddles
    if ((gMatFlags.x & MAT_WET_ASPHALT) && wetness > 0.02) {
        float puddleNoise = Fbm2D(inp.worldPos.xz * 0.026);
        float puddleMask = smoothstep(0.54 - wetness * 0.16, 0.76 - wetness * 0.12, puddleNoise) * wetness;
        float dampMask = wetness * 0.55;
        albedo *= lerp(1.0, 0.74, saturate(dampMask * 0.45 + puddleMask * 0.55));
        roughness = lerp(roughness, 0.34, dampMask);
        roughness = lerp(roughness, 0.042, puddleMask);
        N = normalize(lerp(N, float3(0.0, 1.0, 0.0), puddleMask * 0.92));
        clearcoat = max(clearcoat, puddleMask * 0.95);
    }

    // Architectural Mirror Curtain-Wall Glass + 3D Interior Parallax Mapping
    float glassMask = 0.0;
    if (gMatFlags.x & MAT_GLASS_FACADE) {
        glassMask = smoothstep(0.34, 0.13, ormSample.g) * smoothstep(0.62, 0.32, ormSample.b);
        if (glassMask > 0.01) {
            float2 paneGrid  = float2(8.0, 6.0);
            float2 paneId    = floor(inp.uv * paneGrid);
            float2 paneLocal = frac(inp.uv * paneGrid) - 0.5;
            float  tiltX     = (Hash21(paneId + 3.1) - 0.5) * 0.055 + paneLocal.x * 0.040;
            float  tiltY     = (Hash21(paneId + 9.7) - 0.5) * 0.055 + paneLocal.y * 0.040;
            N = normalize(N + (T_geom * tiltX + B_geom * tiltY) * glassMask);

            roughness = lerp(roughness, 0.032, glassMask);
            metallic  = lerp(metallic, 0.10, glassMask);
            clearcoat = max(clearcoat, glassMask * 1.0);
            albedo    = lerp(albedo, albedo * 0.18, glassMask);
        }
    }

    // Rich dielectric automotive clearcoat (preserves saturated crimson/blue pigments + crisp sky reflections)
    if (gMatFlags.x & MAT_CAR_PAINT) {
        metallic  = 0.24;
        roughness = 0.22;
        clearcoat = 1.0;
    }

    // Dark reflective vehicle windshield glass
    if (gMatFlags.x & MAT_GLASS) {
        albedo    *= 0.14;
        metallic  = 0.12;
        roughness = 0.045;
        clearcoat = 1.0;
    }

    roughness = clamp(roughness, 0.03, 0.98);

    float3 V = normalize(gCamPos.xyz - inp.worldPos);
    float3 L = normalize(gSunDir.xyz);
    float3 H = normalize(V + L);

    float NdotV = max(dot(N, V), 1e-4);
    float NdotL = max(dot(N, L), 0.0);
    float NdotH = max(dot(N, H), 0.0);
    float VdotH = max(dot(V, H), 0.0);

    float3 F0 = lerp(float3(0.04, 0.04, 0.04), albedo, metallic);
    if (glassMask > 0.01) {
        float3 glassF0 = float3(0.30, 0.37, 0.45) * lerp(float3(1.0, 1.0, 1.0), tintLinear, 0.42);
        F0 = lerp(F0, glassF0, glassMask);
    }

    float  D  = DistributionGGX(NdotH, roughness);
    float  G  = GeometrySmith(NdotV, NdotL, roughness);
    float3 F  = FresnelSchlick(VdotH, F0);

    float3 specBRDF = (D * G * F) / max(4.0 * NdotV * NdotL, 1e-4);
    float3 kD = (1.0 - F) * (1.0 - metallic);
    float3 diffBRDF = kD * albedo / PI;

    // Optional clearcoat specular lobe
    float3 clearcoatSpec = 0.0;
    if (clearcoat > 0.01) {
        float Dc = DistributionGGX(NdotH, 0.05);
        float Gc = GeometrySmith(NdotV, NdotL, 0.05);
        float Fc = FresnelSchlick(VdotH, float3(0.04, 0.04, 0.04)).r;
        clearcoatSpec = (Dc * Gc * Fc / max(4.0 * NdotV * NdotL, 1e-4)) * clearcoat * 0.80;
    }

    float shadow = SampleCascadedShadow(gShadowMap, gShadowCmp, inp.worldPos, N, inp.viewZ);
    float3 directLight = (diffBRDF + specBRDF + clearcoatSpec) * gSunColor.rgb * NdotL * shadow;

    // Analytical Urban Lighting: Avenue Streetlight Pools + Player Dual Headlights + Police Strobe
    if (inp.worldPos.y < 16.0 && inp.viewZ < 175.0 && glassMask < 0.75) {
        // 1. Closest Avenue Streetlight along the 42m road axes
        float3 lampNS = float3(round(inp.worldPos.x / 42.0) * 42.0 + 6.2, 6.2, round(inp.worldPos.z / 21.0) * 21.0);
        float3 lampEW = float3(round(inp.worldPos.x / 21.0) * 21.0, 6.2, round(inp.worldPos.z / 42.0) * 42.0 + 6.2);
        float3 dNS = lampNS - inp.worldPos;
        float3 dEW = lampEW - inp.worldPos;
        float3 nearLamp = (dot(dNS, dNS) < dot(dEW, dEW)) ? lampNS : lampEW;
        float streetStr = lerp(0.55, 1.95, gSkyZenith.w);
        directLight += EvaluatePointOrSpotLight(
            nearLamp, float3(1.0, 0.70, 0.36) * streetStr, 22.0, 1.0,
            inp.worldPos, N, V, albedo, F0, roughness, metallic
        );

        // 2. Player Vehicle Xenon Headlight Beam
        if (gHeadlightPos.w > 0.01) {
            float3 toFragDir = normalize(inp.worldPos - gHeadlightPos.xyz);
            float spotDot = dot(toFragDir, normalize(gHeadlightDir.xyz));
            float spotCone = smoothstep(0.66, 0.93, spotDot);
            if (spotCone > 0.005) {
                directLight += EvaluatePointOrSpotLight(
                    gHeadlightPos.xyz, float3(1.18, 1.12, 0.98) * (4.2 * gHeadlightPos.w), 42.0, spotCone,
                    inp.worldPos, N, V, albedo, F0, roughness, metallic
                );
            }
        }

        // 3. Nearest Police Cruiser Flashing Red/Blue Lightbar
        if (gPoliceLightPos.w > 0.01) {
            float pulse = sin(gHeadlightDir.w * 18.0);
            float3 polCol = (pulse >= 0.0) ? float3(2.2, 0.14, 0.10) : float3(0.12, 0.42, 2.5);
            directLight += EvaluatePointOrSpotLight(
                gPoliceLightPos.xyz, polCol * (2.6 * gPoliceLightPos.w), 28.0, 1.0,
                inp.worldPos, N, V, albedo, F0, roughness, metallic
            );
        }
    }

    // Ambient / Hemisphere irradiance + Mirror IBL reflections
    float hemi = N.y * 0.5 + 0.5;
    float3 irrUp   = gSkyZenith.rgb * 0.36 + gSkyHorizon.rgb * 0.45;
    float3 irrDown = float3(0.07, 0.08, 0.11);
    float3 irradiance = lerp(irrDown, irrUp, hemi);
    float3 kS_IBL = FresnelSchlickRoughness(NdotV, F0, roughness);
    float3 kD_IBL = (1.0 - kS_IBL) * (1.0 - metallic);
    float3 indirectDiff = kD_IBL * albedo * irradiance * (1.0 - glassMask * 0.85);

    float3 R = reflect(-V, N);
    float3 envSpec = (gRenderFlags.x & RF_IBL)
        ? EvaluateSkyColor(R, roughness)
        : lerp(gSkyHorizon.rgb, gSkyZenith.rgb, 0.4) * 0.55;
    float3 indirectSpec = envSpec * kS_IBL * lerp(0.95, 0.25, roughness);

    if (clearcoat > 0.01 && (gRenderFlags.x & RF_IBL)) {
        float ccFresnel = 0.04 + 0.96 * pow(saturate(1.0 - NdotV), 5.0);
        indirectSpec += EvaluateSkyColor(R, 0.038) * ccFresnel * clearcoat * 0.96;
    }

    // 3D Interior Parallax Rooms visible behind mirror-reflective facade glass
    float3 interiorGlow = 0.0;
    if (glassMask > 0.01) {
        float3 interiorCol = ComputeInteriorParallax(inp.uv, inp.worldPos, V, T_geom, B_geom, N_geom, gSkyZenith.w);
        float glassFresnel = saturate(kS_IBL.g + 0.18);
        interiorGlow = interiorCol * (1.0 - glassFresnel * 0.70) * glassMask;
        indirectSpec += envSpec * glassMask * lerp(0.32, 0.65, saturate(1.0 - NdotV));
    }

    float3 ambient = (indirectDiff + indirectSpec + interiorGlow) * ao;

    // Emissive contribution (headlights, brakelights, neon crowns, illuminated storefronts, billboards, police strobes)
    float3 emissive = gEmissiveTint.rgb * gEmissiveTint.w;
    if (gMatFlags.x & MAT_HAS_EMISSIVE_TEX) {
        float3 emTex = pow(max(gEmissiveTex.Sample(gWrapSamp, inp.uv).rgb, 0.0), 2.2);
        if (gMatFlags.x & MAT_NEON_EMISSIVE) {
            float neonScale = lerp(1.55, 3.10, gSkyZenith.w);
            emissive += emTex * tintLinear * max(gEmissiveTint.w, 1.0) * neonScale;
        } else {
            float nightBoost = (gMatFlags.x & MAT_BUILDING_EMISSIVE) ? lerp(0.24, 2.35, gSkyZenith.w) : 1.0;
            emissive += emTex * max(gEmissiveTint.w, 1.0) * nightBoost;
        }
    }

    float3 hdr = directLight + ambient + emissive;
    hdr = ApplyAerialFog(hdr, inp.worldPos);

    // Encode view-space normal and roughness into MRT1 for SSAO
    float3 viewN = normalize(mul(float4(N, 0.0), gView).xyz);

    PSOut outp;
    outp.hdrColor = float4(max(hdr, 0.0), alpha);
    outp.viewNormalRough = float4(viewN * 0.5 + 0.5, roughness);
    return outp;
}