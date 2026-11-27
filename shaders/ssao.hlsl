#include "common.hlsli"

Texture2D<float>  gDepthTex  : register(t0);
Texture2D<float4> gNormalTex : register(t1);
SamplerState      gPointSamp : register(s2);
SamplerState      gLinearSamp: register(s1);

struct VSOutFS {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

VSOutFS VS_Fullscreen(uint vid : SV_VertexID) {
    VSOutFS o;
    float2 p = float2((vid == 1) ? 3.0 : -1.0, (vid == 2) ? -3.0 : 1.0);
    o.pos = float4(p, 0.0, 1.0);
    o.uv  = p * float2(0.5, -0.5) + 0.5;
    return o;
}

float3 ReconstructViewPos(float2 uv, float depth) {
    float2 ndc = uv * float2(2.0, -2.0) + float2(-1.0, 1.0);
    float4 viewP = mul(float4(ndc, depth, 1.0), gInvProj);
    return viewP.xyz / max(viewP.w, 1e-5);
}

static const float3 kHemisphere[16] = {
    float3( 0.049,  0.044,  0.105),
    float3(-0.088,  0.062,  0.120),
    float3( 0.140, -0.075,  0.085),
    float3(-0.125, -0.110,  0.145),
    float3( 0.055,  0.220,  0.095),
    float3(-0.210,  0.130,  0.160),
    float3( 0.250,  0.120,  0.210),
    float3(-0.090, -0.270,  0.180),
    float3( 0.340, -0.140,  0.220),
    float3(-0.320,  0.250,  0.240),
    float3( 0.180,  0.390,  0.260),
    float3(-0.410, -0.220,  0.290),
    float3( 0.480,  0.260,  0.310),
    float3(-0.260,  0.490,  0.330),
    float3( 0.320, -0.510,  0.350),
    float3(-0.550, -0.340,  0.380)
};

float PS_SSAO(VSOutFS inp) : SV_Target0 {
    float depth = gDepthTex.SampleLevel(gPointSamp, inp.uv, 0);
    if (depth >= 0.9999) return 1.0;

    float3 P = ReconstructViewPos(inp.uv, depth);
    float3 N = normalize(gNormalTex.SampleLevel(gLinearSamp, inp.uv, 0).xyz * 2.0 - 1.0);

    float angle = Hash21(inp.pos.xy) * 6.2831853;
    float ca = cos(angle), sa = sin(angle);
    float3 randVec = float3(ca, sa, 0.0);

    float3 T = normalize(randVec - N * dot(randVec, N));
    float3 B = cross(N, T);

    int tapCount = (gRenderFlags.w >= 2) ? 16 : 8;
    float radius = 1.15;
    float occlusion = 0.0;

    [loop]
    for (int i = 0; i < tapCount; ++i) {
        float3 k = kHemisphere[i];
        float3 sampleOffset = T * k.x + B * k.y + N * k.z;
        float3 samplePos = P + sampleOffset * radius;

        float4 projSample = mul(float4(samplePos, 1.0), gProj);
        float2 suv = (projSample.xy / max(projSample.w, 1e-4)) * float2(0.5, -0.5) + 0.5;
        if (suv.x < 0.0 || suv.x > 1.0 || suv.y < 0.0 || suv.y > 1.0) continue;

        float sDepth = gDepthTex.SampleLevel(gPointSamp, suv, 0);
        float sampleViewZ = ReconstructViewPos(suv, sDepth).z;

        float rangeCheck = smoothstep(0.0, 1.0, radius / max(abs(P.z - sampleViewZ), 0.001));
        occlusion += ((sampleViewZ <= samplePos.z - 0.04) ? 1.0 : 0.0) * rangeCheck;
    }

    float ao = 1.0 - (occlusion / (float)tapCount) * 0.92;
    return saturate(pow(saturate(ao), 1.35));
}

Texture2D<float> gAoInput : register(t0);
Texture2D<float> gBlurDepth : register(t1);

float PS_SSAOBlur(VSOutFS inp) : SV_Target0 {
    uint tw, th;
    gAoInput.GetDimensions(tw, th);
    float2 texel = 1.0 / float2(max(tw, 1u), max(th, 1u));

    float centerAo = gAoInput.SampleLevel(gLinearSamp, inp.uv, 0);
    float centerD  = gBlurDepth.SampleLevel(gPointSamp, inp.uv, 0);
    if (centerD >= 0.9999) return 1.0;

    float sum = centerAo;
    float wSum = 1.0;

    [unroll]
    for (int y = -1; y <= 1; ++y) {
        [unroll]
        for (int x = -1; x <= 1; ++x) {
            if (x == 0 && y == 0) continue;
            float2 suv = inp.uv + float2(x, y) * texel * 1.5;
            float sAo = gAoInput.SampleLevel(gLinearSamp, suv, 0);
            float sD  = gBlurDepth.SampleLevel(gPointSamp, suv, 0);
            float w = exp(-abs(sD - centerD) * 600.0);
            sum += sAo * w;
            wSum += w;
        }
    }
    return saturate(sum / max(wSum, 1e-4));
}
