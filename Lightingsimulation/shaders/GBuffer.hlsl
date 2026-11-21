cbuffer PerFrame : register(b0) {
    float4x4 gViewProj;
};

cbuffer PerObject : register(b1) {
    float4x4 gWorld;
    float4x4 gWorldInvTranspose;
    float4   gAlbedoMetallic; // RGB: Albedo (Linear), A: Metallic
    float    gRoughness;
    uint     gMaterialId;
    uint     gLightingId;
    uint     gOutlineMask;
    uint     gUseChecker;
    uint     gUseTextures;
    float2   gPad;
};

Texture2D<float4> gAlbedoTex            : register(t0);
Texture2D<float4> gNormalTex            : register(t1);
Texture2D<float4> gMetallicRoughnessTex : register(t2);

SamplerState gLinearWrap : register(s0);

struct VSInput {
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float2 uv       : TEXCOORD0;
    float4 tangent  : TANGENT;
};

struct VSOutput {
    float4 position     : SV_POSITION;
    float3 worldPos     : TEXCOORD0;
    float3 worldNormal  : TEXCOORD1;
    float2 uv           : TEXCOORD2;
    float4 worldTangent : TEXCOORD3;
};

VSOutput VSMain(VSInput input) {
    VSOutput output;
    float4 worldPos     = mul(gWorld, float4(input.position, 1.0));
    output.position     = mul(gViewProj, worldPos);
    output.worldPos     = worldPos.xyz;
    output.worldNormal  = normalize(mul((float3x3)gWorldInvTranspose, input.normal));
    output.uv           = input.uv;
    output.worldTangent = float4(normalize(mul((float3x3)gWorld, input.tangent.xyz)), input.tangent.w);
    return output;
}

struct PSOutput {
    float4 rt0 : SV_Target0; // Albedo(RGB) / Metallic(A)
    float4 rt1 : SV_Target1; // WorldNormal(RGB) / Roughness(A)
    uint4  rt2 : SV_Target2; // MaterialID(R) / LightingID(G) / OutlineMask(B) / Reserved(A)
};

PSOutput PSMain(VSOutput input) {
    PSOutput output;

    float3 albedo    = gAlbedoMetallic.rgb;
    float  metallic  = gAlbedoMetallic.a;
    float  roughness = gRoughness;
    float3 N         = normalize(input.worldNormal);

    if (gUseTextures != 0) {
        albedo *= gAlbedoTex.Sample(gLinearWrap, input.uv).rgb;

        float4 mr = gMetallicRoughnessTex.Sample(gLinearWrap, input.uv);
        roughness *= mr.g; // glTF 2.0 規約: G = Roughness
        metallic  *= mr.b; // glTF 2.0 規約: B = Metallic

        float3 tangentSample = gNormalTex.Sample(gLinearWrap, input.uv).xyz * 2.0 - 1.0;
        float3 T = normalize(input.worldTangent.xyz - N * dot(N, input.worldTangent.xyz));
        float3 B = cross(N, T) * input.worldTangent.w;
        N = normalize(T * tangentSample.x + B * tangentSample.y + N * tangentSample.z);
    }

    if (gUseChecker != 0) {
        float2 cell = floor(input.worldPos.xz * 1.0);
        float checker = fmod(abs(cell.x + cell.y), 2.0);
        albedo = lerp(albedo * 0.55, albedo, checker);
    }

    output.rt0 = float4(albedo, saturate(metallic));
    output.rt1 = float4(N, clamp(roughness, 0.04, 1.0));
    output.rt2 = uint4(gMaterialId, gLightingId, gOutlineMask, 0);
    return output;
}
