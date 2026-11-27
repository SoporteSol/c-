#include "common.hlsli"

Texture2D<float4> gHdrTex   : register(t0);
Texture2D<float>  gSsaoTex  : register(t1);
Texture2D<float4> gBloomTex : register(t2);
Texture2D<float>  gDepthTex : register(t3);

SamplerState gLinearSamp : register(s1);
SamplerState gPointSamp  : register(s2);

struct VSOutPP {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

VSOutPP VS_Fullscreen(uint vid : SV_VertexID) {
    VSOutPP o;
    float2 p = float2((vid == 1) ? 3.0 : -1.0, (vid == 2) ? -3.0 : 1.0);
    o.pos = float4(p, 0.0, 1.0);
    o.uv  = p * float2(0.5, -0.5) + 0.5;
    return o;
}

float3 ACESFilm(float3 x) {
    float a = 2.51;
    float b = 0.03;
    float c = 2.43;
    float d = 0.59;
    float e = 0.14;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

float4 PS_BloomBright(VSOutPP inp) : SV_Target0 {
    float3 hdr = gHdrTex.SampleLevel(gLinearSamp, inp.uv, 0).rgb;
    float luma = dot(hdr, float3(0.2126, 0.7152, 0.0722));
    float threshold = 1.05;
    float knee = 0.35;
    float soft = luma - threshold + knee;
    soft = clamp(soft, 0.0, 2.0 * knee);
    soft = soft * soft / (4.0 * knee + 1e-5);
    float contrib = max(soft, luma - threshold) / max(luma, 1e-4);
    return float4(hdr * max(contrib, 0.0), 1.0);
}

static const float kGaussW[5] = { 0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216 };

float4 BlurPass(float2 uv, float2 dir) {
    uint tw, th;
    gHdrTex.GetDimensions(tw, th);
    float2 texel = 1.0 / float2(max(tw, 1u), max(th, 1u));
    float3 res = gHdrTex.SampleLevel(gLinearSamp, uv, 0).rgb * kGaussW[0];
    [unroll]
    for (int i = 1; i < 5; ++i) {
        float2 off = dir * texel * (float)i * 1.35;
        res += gHdrTex.SampleLevel(gLinearSamp, uv + off, 0).rgb * kGaussW[i];
        res += gHdrTex.SampleLevel(gLinearSamp, uv - off, 0).rgb * kGaussW[i];
    }
    return float4(res, 1.0);
}

float4 PS_BloomBlurH(VSOutPP inp) : SV_Target0 {
    return BlurPass(inp.uv, float2(1.0, 0.0));
}

float4 PS_BloomBlurV(VSOutPP inp) : SV_Target0 {
    return BlurPass(inp.uv, float2(0.0, 1.0));
}

float3 ToneMapSample(float2 uv) {
    float3 hdr = gHdrTex.SampleLevel(gLinearSamp, uv, 0).rgb;
    if (gRenderFlags.w > 0) {
        float ao = gSsaoTex.SampleLevel(gLinearSamp, uv, 0);
        float d  = gDepthTex.SampleLevel(gPointSamp, uv, 0);
        float aoMask = (d < 0.9999) ? lerp(0.55, 1.0, ao) : 1.0;
        hdr *= aoMask;
    }
    if (gRenderFlags.x & RF_BLOOM) {
        float3 bloom = gBloomTex.SampleLevel(gLinearSamp, uv, 0).rgb;
        hdr += bloom * gFogParams.y;
    }
    // Subtle sun shaft / volumetric haze glow toward the sun
    if (gRenderFlags.x & RF_VOLUMETRIC) {
        float4 sunClip = mul(float4(gCamPos.xyz + normalize(gSunDir.xyz) * 500.0, 1.0), gViewProj);
        if (sunClip.w > 0.0) {
            float2 sunUV = (sunClip.xy / sunClip.w) * float2(0.5, -0.5) + 0.5;
            float distToSun = length(uv - sunUV);
            float sunDepth = gDepthTex.SampleLevel(gPointSamp, saturate(sunUV), 0);
            float skyOpen = (sunDepth > 0.999) ? 1.0 : 0.25;
            float shaft = exp(-distToSun * 4.5) * 0.22 * skyOpen * (1.0 - gSkyZenith.w * 0.9);
            hdr += gSunColor.rgb * shaft;
        }
    }

    hdr *= max(gSunColor.w, 0.4);
    float3 mapped = ACESFilm(hdr);
    return pow(max(mapped, 1e-4), 1.0 / 2.2);
}

float3 FastToneSample(float2 uv) {
    float3 hdr = gHdrTex.SampleLevel(gLinearSamp, uv, 0).rgb;
    if (gRenderFlags.x & RF_BLOOM) {
        hdr += gBloomTex.SampleLevel(gLinearSamp, uv, 0).rgb * gFogParams.y;
    }
    hdr *= max(gSunColor.w, 0.4);
    float3 mapped = ACESFilm(hdr);
    return pow(max(mapped, 1e-4), 1.0 / 2.2);
}

float4 PS_Composite(VSOutPP inp) : SV_Target0 {
    float3 center = ToneMapSample(inp.uv);
    if (!(gRenderFlags.x & RF_FXAA)) {
        return float4(center, 1.0);
    }

    uint tw, th;
    gHdrTex.GetDimensions(tw, th);
    float2 texel = 1.0 / float2(max(tw, 1u), max(th, 1u));

    float3 rgbNW = FastToneSample(inp.uv + float2(-1.0, -1.0) * texel);
    float3 rgbNE = FastToneSample(inp.uv + float2( 1.0, -1.0) * texel);
    float3 rgbSW = FastToneSample(inp.uv + float2(-1.0,  1.0) * texel);
    float3 rgbSE = FastToneSample(inp.uv + float2( 1.0,  1.0) * texel);

    float3 lumaVec = float3(0.299, 0.587, 0.114);
    float lumaNW = dot(rgbNW, lumaVec);
    float lumaNE = dot(rgbNE, lumaVec);
    float lumaSW = dot(rgbSW, lumaVec);
    float lumaSE = dot(rgbSE, lumaVec);
    float lumaM  = dot(center, lumaVec);

    float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
    float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));
    float contrast = lumaMax - lumaMin;
    if (contrast < max(0.0312, lumaMax * 0.125)) {
        return float4(center, 1.0);
    }

    float2 dir;
    dir.x = -((lumaNW + lumaNE) - (lumaSW + lumaSE));
    dir.y =  ((lumaNW + lumaSW) - (lumaNE + lumaSE));
    float dirReduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * 0.03125, 1.0 / 128.0);
    float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
    dir = clamp(dir * rcpDirMin, -6.0, 6.0) * texel;

    float3 rgbA = 0.5 * (
        ToneMapSample(inp.uv + dir * (1.0 / 3.0 - 0.5)) +
        ToneMapSample(inp.uv + dir * (2.0 / 3.0 - 0.5))
    );
    float3 rgbB = rgbA * 0.5 + 0.25 * (
        ToneMapSample(inp.uv + dir * -0.5) +
        ToneMapSample(inp.uv + dir *  0.5)
    );
    float lumaB = dot(rgbB, lumaVec);
    float3 finalCol = (lumaB < lumaMin || lumaB > lumaMax) ? rgbA : rgbB;
    return float4(finalCol, 1.0);
}
