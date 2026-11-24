cbuffer ShadowCB : register(b0) {
    float4x4 gLightViewProj;
    float4x4 gWorld;
};

cbuffer BoneCB : register(b1) {
    uint     gHasSkinning;
    float3   gBonePad;
    float4x4 gBoneMatrices[256];
};

struct VSInput {
    float3 position    : POSITION;
    float3 normal      : NORMAL;
    float2 uv          : TEXCOORD0;
    float4 tangent     : TANGENT;
    uint4  boneIndices : BLENDINDICES;
    float4 boneWeights : BLENDWEIGHT;
};

float4 VSMain(VSInput input) : SV_POSITION {
    float3 localPos = input.position;
    if (gHasSkinning != 0u) {
        float weightSum = input.boneWeights.x + input.boneWeights.y + input.boneWeights.z + input.boneWeights.w;
        if (weightSum > 1e-4) {
            float4 pos4 = float4(0.0, 0.0, 0.0, 0.0);
            [unroll]
            for (int i = 0; i < 4; ++i) {
                float w = input.boneWeights[i];
                if (w > 0.0) {
                    uint idx = min(input.boneIndices[i], 255u);
                    pos4 += mul(gBoneMatrices[idx], float4(localPos, 1.0)) * w;
                }
            }
            localPos = pos4.xyz;
        }
    }
    float4 worldPos = mul(gWorld, float4(localPos, 1.0));
    return mul(gLightViewProj, worldPos);
}
