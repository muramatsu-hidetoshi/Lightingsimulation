struct LightData {
    float3 position;
    uint   type;
    float3 direction;
    float  range;
    float3 color;
    float  intensity;
    float  innerCos;
    float  outerCos;
    int    shadowIndex;
    uint   lightingMask;
    float3 right;
    float  sizeX;
    float3 up;
    float  sizeY;
    float3 secondaryColor;
    int    cookieIndex;
};

cbuffer PerFrameCB : register(b0) {
    float4x4 gViewProj;
    float3   gCameraPos;
    uint     gLightCount;
    float    gIblIntensity;
    float    gIblRotation;
    float    gMaxPrefilterLod;
    float    gPadFrame;
};

cbuffer PerObjectCB : register(b1) {
    float4x4 gWorld;
    float4x4 gWorldInvTranspose;
    float4   gAlbedoMetallic;
    float4   gUvTransform;
    float    gRoughness;
    float    gOpacity;
    uint     gUseTextures;
    uint     gPadObj;
};

cbuffer BoneCB : register(b2) {
    uint     gHasSkinning;
    float3   gBonePad;
    float4x4 gBoneMatrices[256];
};

Texture2D<float4>           gAlbedoTex            : register(t0);
Texture2D<float4>           gNormalTex            : register(t1);
Texture2D<float4>           gMetallicRoughnessTex : register(t2);
StructuredBuffer<LightData> gLights               : register(t3);
TextureCube<float4>         gIrradianceMap        : register(t4);
TextureCube<float4>         gPrefilterMap         : register(t5);
Texture2D<float2>           gBrdfLut              : register(t6);

SamplerState gLinearWrap  : register(s0);
SamplerState gLinearClamp : register(s1);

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

static const float PI = 3.14159265359;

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

float DistributionGGX(float NdotH, float roughness) {
    float a  = roughness * roughness;
    float a2 = a * a;
    float d  = (NdotH * NdotH) * (a2 - 1.0) + 1.0;
    return a2 / max(PI * d * d, 1e-5);
}

float GeometrySchlickGGX(float NdotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / max(NdotV * (1.0 - k) + k, 1e-5);
}

float3 FresnelSchlick(float cosTheta, float3 F0) {
    return F0 + (1.0 - F0) * pow(saturate(1.0 - cosTheta), 5.0);
}

float3 FresnelSchlickRoughness(float cosTheta, float3 F0, float roughness) {
    float invR = 1.0 - roughness;
    return F0 + (max(float3(invR, invR, invR), F0) - F0) * pow(saturate(1.0 - cosTheta), 5.0);
}

float3 RotateY(float3 v, float rad) {
    float s, c;
    sincos(rad, s, c);
    return float3(c * v.x + s * v.z, v.y, -s * v.x + c * v.z);
}

float4 PSMain(VSOutput input) : SV_Target0 {
    float3 albedo    = gAlbedoMetallic.rgb;
    float  metallic  = saturate(gAlbedoMetallic.a);
    float  roughness = clamp(gRoughness, 0.04, 1.0);
    float3 N         = normalize(input.worldNormal);

    if (gUseTextures != 0u) {
        float2 uv = input.uv * gUvTransform.xy + gUvTransform.zw;
        albedo *= gAlbedoTex.Sample(gLinearWrap, uv).rgb;
        float4 mr = gMetallicRoughnessTex.Sample(gLinearWrap, uv);
        roughness = clamp(roughness * mr.g, 0.04, 1.0);
        metallic  = saturate(metallic * mr.b);

        float3 tangentSample = gNormalTex.Sample(gLinearWrap, uv).xyz * 2.0 - 1.0;
        float3 T = normalize(input.worldTangent.xyz - N * dot(N, input.worldTangent.xyz));
        float3 B = cross(N, T) * input.worldTangent.w;
        N = normalize(T * tangentSample.x + B * tangentSample.y + N * tangentSample.z);
    }

    float3 V     = normalize(gCameraPos - input.worldPos);
    float  NdotV = max(dot(N, V), 1e-4);
    float3 R     = reflect(-V, N);
    float3 F0    = lerp(float3(0.04, 0.04, 0.04), albedo, metallic);

    float3 directTotal = float3(0.0, 0.0, 0.0);
    uint   count       = min(gLightCount, 64u);
    for (uint i = 0u; i < count; ++i) {
        LightData l = gLights[i];
        if (l.intensity <= 0.0) {
            continue;
        }
        if (l.type == 5u) {
            float3 hemi = lerp(l.secondaryColor, l.color, N.y * 0.5 + 0.5);
            directTotal += (albedo / PI) * hemi * l.intensity;
            continue;
        }

        float3 L     = float3(0.0, 1.0, 0.0);
        float  atten = 1.0;
        if (l.type == 0u) {
            L = normalize(-l.direction);
        } else {
            float3 toL  = l.position - input.worldPos;
            float  dSq  = dot(toL, toL);
            float  dist = sqrt(max(dSq, 1e-6));
            L = toL / dist;
            float ratio  = saturate(dist / max(l.range, 0.01));
            float window = pow(saturate(1.0 - pow(ratio, 4.0)), 2.0);
            atten = window / (dSq + 1.0);
            if (l.type == 2u || l.type == 6u) {
                atten *= smoothstep(l.outerCos, l.innerCos, dot(-L, normalize(l.direction)));
            }
        }
        if (atten <= 0.0) {
            continue;
        }

        float NdotL = max(dot(N, L), 0.0);
        if (NdotL <= 0.0) {
            continue;
        }

        float3 H = normalize(V + L);
        float  D = DistributionGGX(max(dot(N, H), 0.0), roughness);
        float  G = GeometrySchlickGGX(NdotV, roughness) * GeometrySchlickGGX(NdotL, roughness);
        float3 F = FresnelSchlick(max(dot(H, V), 0.0), F0);

        float3 spec = (D * G * F) / max(4.0 * NdotV * NdotL, 1e-4);
        float3 kD   = (1.0 - F) * (1.0 - metallic);
        float3 diff = kD * albedo / PI;
        directTotal += (diff + spec) * l.color * (l.intensity * atten * NdotL);
    }

    float3 F_ibl       = FresnelSchlickRoughness(NdotV, F0, roughness);
    float3 kD_ibl      = (1.0 - F_ibl) * (1.0 - metallic);
    float3 irradiance  = gIrradianceMap.SampleLevel(gLinearClamp, RotateY(N, gIblRotation), 0).rgb;
    float3 prefiltered = gPrefilterMap.SampleLevel(gLinearClamp, RotateY(R, gIblRotation), roughness * gMaxPrefilterLod).rgb;
    float2 brdf        = gBrdfLut.SampleLevel(gLinearClamp, float2(NdotV, roughness), 0).rg;

    float3 diffuseIBL  = kD_ibl * irradiance * albedo;
    float3 specularIBL = prefiltered * (F_ibl * brdf.x + brdf.y);
    float3 finalColor  = directTotal + (diffuseIBL + specularIBL) * gIblIntensity;

    // フレネル反射が強い斜め視点ほど不透明度を少し高める (ガラス物理近似)
    float finalAlpha = saturate(gOpacity + F_ibl.r * 0.35);
    return float4(finalColor, finalAlpha);
}
