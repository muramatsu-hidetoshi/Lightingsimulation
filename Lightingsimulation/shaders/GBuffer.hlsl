cbuffer PerFrame : register(b0) {
    float4x4 gViewProj;
};

cbuffer PerObject : register(b1) {
    float4x4 gWorld;
    float4   gAlbedoMetallic; // RGB: Albedo (Linear), A: Metallic
    float    gRoughness;
    uint     gMaterialId;
    uint     gLightingId;
    uint     gOutlineMask;
    uint     gUseChecker;
    float3   gPad;
};

struct VSInput {
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float2 uv       : TEXCOORD0;
};

struct VSOutput {
    float4 position    : SV_POSITION;
    float3 worldPos    : TEXCOORD0;
    float3 worldNormal : TEXCOORD1;
    float2 uv          : TEXCOORD2;
};

VSOutput VSMain(VSInput input) {
    VSOutput output;
    float4 worldPos    = mul(gWorld, float4(input.position, 1.0));
    output.position    = mul(gViewProj, worldPos);
    output.worldPos    = worldPos.xyz;
    output.worldNormal = normalize(mul((float3x3)gWorld, input.normal));
    output.uv          = input.uv;
    return output;
}

struct PSOutput {
    float4 rt0 : SV_Target0; // Albedo(RGB) / Metallic(A)
    float4 rt1 : SV_Target1; // WorldNormal(RGB) / Roughness(A)
    uint4  rt2 : SV_Target2; // MaterialID(R) / LightingID(G) / OutlineMask(B) / Reserved(A)
};

PSOutput PSMain(VSOutput input) {
    PSOutput output;

    float3 albedo = gAlbedoMetallic.rgb;
    if (gUseChecker != 0) {
        float2 cell = floor(input.worldPos.xz * 1.0);
        float checker = fmod(abs(cell.x + cell.y), 2.0);
        albedo = lerp(albedo * 0.55, albedo, checker);
    }

    output.rt0 = float4(albedo, gAlbedoMetallic.a);
    output.rt1 = float4(normalize(input.worldNormal), clamp(gRoughness, 0.04, 1.0));
    output.rt2 = uint4(gMaterialId, gLightingId, gOutlineMask, 0);
    return output;
}
