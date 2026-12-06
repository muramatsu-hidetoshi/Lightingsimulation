cbuffer PerFrame : register(b0) {
    float4x4 gViewProj;
};

cbuffer PerObject : register(b1) {
    float4x4 gWorld;
    float4x4 gWorldInvTranspose;
    float4   gAlbedoMetallic; // RGB: Albedo (Linear), A: Metallic
    float4   gUvTransform;    // xy: Scale, zw: Offset
    float    gRoughness;
    uint     gMaterialId;
    uint     gLightingId;
    uint     gOutlineMask;
    uint     gUseChecker;
    uint     gUseTextures;
    float    gHologramDither;
    uint     gMaterialIndex;
    uint     gEntityId;
    float3   gObjPad;
};

cbuffer BoneCB : register(b2) {
    uint     gHasSkinning;
    float3   gBonePad;
    float4x4 gBoneMatrices[256];
};

Texture2D<float4> gAlbedoTex            : register(t0);
Texture2D<float4> gNormalTex            : register(t1);
Texture2D<float4> gMetallicRoughnessTex : register(t2);

SamplerState gLinearWrap : register(s0);

struct VSInput {
    float3 position    : POSITION;
    float3 normal      : NORMAL;
    float2 uv          : TEXCOORD0;
    float4 tangent     : TANGENT;
    uint4  boneIndices : BLENDINDICES;
    float4 boneWeights : BLENDWEIGHT;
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
    float3 localPos     = input.position;
    float3 localNormal  = input.normal;
    float3 localTangent = input.tangent.xyz;

    if (gHasSkinning != 0u) {
        float weightSum = input.boneWeights.x + input.boneWeights.y + input.boneWeights.z + input.boneWeights.w;
        if (weightSum > 1e-4) {
            float4 pos4 = float4(0.0, 0.0, 0.0, 0.0);
            float3 nrm3 = float3(0.0, 0.0, 0.0);
            float3 tan3 = float3(0.0, 0.0, 0.0);
            [unroll]
            for (int i = 0; i < 4; ++i) {
                float w = input.boneWeights[i];
                if (w > 0.0) {
                    uint idx = min(input.boneIndices[i], 255u);
                    float4x4 m = gBoneMatrices[idx];
                    pos4 += mul(m, float4(localPos, 1.0)) * w;
                    nrm3 += mul((float3x3)m, localNormal) * w;
                    tan3 += mul((float3x3)m, localTangent) * w;
                }
            }
            localPos     = pos4.xyz;
            localNormal  = normalize(nrm3);
            localTangent = normalize(tan3);
        }
    }

    float4 worldPos     = mul(gWorld, float4(localPos, 1.0));
    output.position     = mul(gViewProj, worldPos);
    output.worldPos     = worldPos.xyz;
    output.worldNormal  = normalize(mul((float3x3)gWorldInvTranspose, localNormal));
    output.uv           = input.uv;
    output.worldTangent = float4(normalize(mul((float3x3)gWorld, localTangent)), input.tangent.w);
    return output;
}

struct PSOutput {
    float4 rt0 : SV_Target0; // Albedo(RGB) / Metallic(A)
    float4 rt1 : SV_Target1; // WorldNormal(RGB) / Roughness(A)
    uint4  rt2 : SV_Target2; // MaterialID(R) / LightingID(G) / OutlineMask(B) / MaterialIndex(A)
    uint   rt3 : SV_Target3; // EntityId
};

PSOutput PSMain(VSOutput input) {
    PSOutput output;

    // Hologram (MaterialID == 4): スクリーン空間 4x4 Bayer ディザ透過
    if (gMaterialId == 4u && gHologramDither > 0.001) {
        static const float bayer4x4[16] = {
             0.0 / 16.0,  8.0 / 16.0,  2.0 / 16.0, 10.0 / 16.0,
            12.0 / 16.0,  4.0 / 16.0, 14.0 / 16.0,  6.0 / 16.0,
             3.0 / 16.0, 11.0 / 16.0,  1.0 / 16.0,  9.0 / 16.0,
            15.0 / 16.0,  7.0 / 16.0, 13.0 / 16.0,  5.0 / 16.0
        };
        uint2 p = uint2(input.position.xy) & 3u;
        float threshold = bayer4x4[p.y * 4u + p.x];
        if (gHologramDither > threshold) {
            clip(-1);
        }
    }

    float3 albedo    = gAlbedoMetallic.rgb;
    float  metallic  = gAlbedoMetallic.a;
    float  roughness = gRoughness;
    float3 N         = normalize(input.worldNormal);

    // Flat / Faceted (MaterialID == 6): 微分から幾何学的な面法線を算出
    if (gMaterialId == 6u) {
        float3 dpdx = ddx(input.worldPos);
        float3 dpdy = ddy(input.worldPos);
        float3 faceN = normalize(cross(dpdy, dpdx));
        if (dot(faceN, N) < 0.0) {
            faceN = -faceN;
        }
        N = faceN;
    }

    if (gUseTextures == 2) {
        float2 uv = input.uv * gUvTransform.xy + gUvTransform.zw;
        albedo = float3(frac(uv), 0.0);
    } else if (gUseTextures != 0) {
        float2 uv = input.uv * gUvTransform.xy + gUvTransform.zw;
        albedo *= gAlbedoTex.Sample(gLinearWrap, uv).rgb;

        float4 mr = gMetallicRoughnessTex.Sample(gLinearWrap, uv);
        roughness *= mr.g; // glTF 2.0 規約: G = Roughness
        metallic  *= mr.b; // glTF 2.0 規約: B = Metallic

        float3 tangentSample = gNormalTex.Sample(gLinearWrap, uv).xyz * 2.0 - 1.0;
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
    output.rt2 = uint4(gMaterialId, gLightingId, gOutlineMask, gMaterialIndex);
    output.rt3 = gEntityId;
    return output;
}
