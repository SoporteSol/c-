#include "common.hlsli"

struct VSInShadow {
    float3 pos     : POSITION;
    float3 normal  : NORMAL;
    float4 tangent : TANGENT;
    float2 uv      : TEXCOORD0;
    float4 color   : COLOR0;
    uint4  joints  : BLENDINDICES0;
    float4 weights : BLENDWEIGHT0;
};

cbuffer ShadowCascadeCB : register(b3) {
    float4x4 gShadowVP;
};

float4 VS_Shadow(VSInShadow v) : SV_Position {
    float3 localPos = v.pos;
    if (gMatFlags.x & MAT_SKINNED) {
        float wSum = v.weights.x + v.weights.y + v.weights.z + v.weights.w;
        if (wSum > 0.001) {
            float4 p4 = float4(localPos, 1.0);
            float3 skinned =
                mul(p4, gBones[min(v.joints.x, 95u)]).xyz * v.weights.x +
                mul(p4, gBones[min(v.joints.y, 95u)]).xyz * v.weights.y +
                mul(p4, gBones[min(v.joints.z, 95u)]).xyz * v.weights.z +
                mul(p4, gBones[min(v.joints.w, 95u)]).xyz * v.weights.w;
            localPos = skinned / wSum;
        }
    }
    float4 worldPos = mul(float4(localPos, 1.0), gWorld);
    return mul(worldPos, gShadowVP);
}
