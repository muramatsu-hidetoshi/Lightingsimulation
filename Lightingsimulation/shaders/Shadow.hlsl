cbuffer ShadowCB : register(b0) {
    float4x4 gLightViewProj;
    float4x4 gWorld;
};

struct VSInput {
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float2 uv       : TEXCOORD0;
};

float4 VSMain(VSInput input) : SV_POSITION {
    float4 worldPos = mul(gWorld, float4(input.position, 1.0));
    return mul(gLightViewProj, worldPos);
}
