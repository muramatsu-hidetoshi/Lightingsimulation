struct LightData {
    float3 position;
    uint   type;         // 0: Directional, 1: Point, 2: Spot
    float3 direction;
    float  range;
    float3 color;
    float  intensity;
    float  innerCos;
    float  outerCos;
    int    shadowIndex;
    uint   lightingMask; // 0: All, bitmask for LightingID
};

cbuffer LightingCB : register(b0) {
    float4x4 gInvViewProj;
    float4x4 gLightViewProj;
    float3   gCameraPos;
    uint     gLightCount;
    float    gShadowBias;
    float    gShadowNormalBias;
    int      gShadowEnabled;
    int      gShadowPcf;
    float    gShadowMapSize;
    int      gSsaoEnabled;
    float    gIblIntensity;
    int      gDrawSkybox;
    float    gMaxPrefilterLod;
    float    gToonBlend;
    float    gToonThreshold;
    float    gToonSoftness;
    float    gToonShadowFloor;
    float    gToonIndirectSat;
    float    gCharaLightPitchScale;
    float2   gPad2;
    float3   gToonShadowTint;
    float    gPad3;
};

Texture2D<float4>         gAlbedoMetallic  : register(t0);
Texture2D<float4>         gNormalRoughness : register(t1);
Texture2D<uint4>          gIds             : register(t2);
Texture2D<float>          gDepth           : register(t3);
Texture2D<float>          gShadowMap       : register(t4);
Texture2D<float>          gSsaoMap         : register(t5);
StructuredBuffer<LightData> gLights        : register(t6);
TextureCube<float4>       gIrradianceMap   : register(t7);
TextureCube<float4>       gPrefilterMap    : register(t8);
Texture2D<float2>         gBrdfLut         : register(t9);
TextureCube<float4>       gEnvMap          : register(t10);

SamplerComparisonState gShadowSampler : register(s0);
SamplerState           gLinearClamp   : register(s1);

struct VSOutput {
    float4 position : SV_POSITION;
    float2 uv       : TEXCOORD0;
};

VSOutput VSMain(uint vertexId : SV_VertexID) {
    VSOutput output;
    float2 uv = float2((vertexId << 1) & 2, vertexId & 2);
    output.position = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    output.uv       = uv;
    return output;
}

static const float PI = 3.14159265359;

float3 ReconstructWorldPos(float2 uv, float depth) {
    float2 ndc = uv * float2(2.0, -2.0) + float2(-1.0, 1.0);
    float4 clipPos = float4(ndc, depth, 1.0);
    float4 worldPos = mul(gInvViewProj, clipPos);
    return worldPos.xyz / worldPos.w;
}

float DistributionGGX(float NdotH, float roughness) {
    float a  = roughness * roughness;
    float a2 = a * a;
    float denom = (NdotH * NdotH) * (a2 - 1.0) + 1.0;
    return a2 / max(PI * denom * denom, 1e-5);
}

float GeometrySchlickGGX(float NdotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / max(NdotV * (1.0 - k) + k, 1e-5);
}

float GeometrySmith(float NdotV, float NdotL, float roughness) {
    return GeometrySchlickGGX(NdotV, roughness) * GeometrySchlickGGX(NdotL, roughness);
}

float3 FresnelSchlick(float cosTheta, float3 F0) {
    return F0 + (1.0 - F0) * pow(saturate(1.0 - cosTheta), 5.0);
}

float3 FresnelSchlickRoughness(float cosTheta, float3 F0, float roughness) {
    float invRough = 1.0 - roughness;
    return F0 + (max(float3(invRough, invRough, invRough), F0) - F0) * pow(saturate(1.0 - cosTheta), 5.0);
}

float3 AdjustSaturation(float3 color, float saturation) {
    float luma = dot(color, float3(0.2126, 0.7152, 0.0722));
    return lerp(float3(luma, luma, luma), color, saturation);
}

float ComputeShadowFactor(float3 worldPos, float3 N) {
    if (gShadowEnabled == 0) {
        return 1.0;
    }

    float4 shadowClip = mul(gLightViewProj, float4(worldPos + N * gShadowNormalBias, 1.0));
    float3 shadowNdc  = shadowClip.xyz / shadowClip.w;
    float2 shadowUv   = shadowNdc.xy * float2(0.5, -0.5) + 0.5;

    if (shadowUv.x < 0.0 || shadowUv.x > 1.0 || shadowUv.y < 0.0 || shadowUv.y > 1.0 || shadowNdc.z > 1.0) {
        return 1.0;
    }

    float compareDepth = shadowNdc.z - gShadowBias;
    if (gShadowPcf == 0) {
        return gShadowMap.SampleCmpLevelZero(gShadowSampler, shadowUv, compareDepth);
    }

    float texelSize = 1.0 / max(gShadowMapSize, 1.0);
    float sum = 0.0;
    [unroll]
    for (int y = -1; y <= 1; ++y) {
        [unroll]
        for (int x = -1; x <= 1; ++x) {
            sum += gShadowMap.SampleCmpLevelZero(gShadowSampler, shadowUv + float2(x, y) * texelSize, compareDepth);
        }
    }
    return sum / 9.0;
}

float4 PSMain(VSOutput input) : SV_Target0 {
    int3 texCoord = int3(input.position.xy, 0);
    float depth = gDepth.Load(texCoord);

    // 背景（深度 1.0）
    if (depth >= 0.99999) {
        if (gDrawSkybox != 0) {
            float3 farWorld = ReconstructWorldPos(input.uv, 1.0);
            float3 rayDir   = normalize(farWorld - gCameraPos);
            return float4(gEnvMap.SampleLevel(gLinearClamp, rayDir, 0).rgb * gIblIntensity, 1.0);
        }
        return float4(0.015, 0.022, 0.045, 1.0);
    }

    float4 rt0 = gAlbedoMetallic.Load(texCoord);
    float4 rt1 = gNormalRoughness.Load(texCoord);
    uint4  rt2 = gIds.Load(texCoord);

    float3 albedo    = rt0.rgb;
    float  metallic  = saturate(rt0.a);
    float3 N         = normalize(rt1.rgb);
    float  roughness = clamp(rt1.a, 0.04, 1.0);
    uint   lightingId = rt2.g;

    float3 worldPos = ReconstructWorldPos(input.uv, depth);
    float3 V = normalize(gCameraPos - worldPos);
    float  NdotV = max(dot(N, V), 1e-4);
    float3 F0 = lerp(float3(0.04, 0.04, 0.04), albedo, metallic);

    float3 directTotal = float3(0.0, 0.0, 0.0);
    for (uint i = 0; i < gLightCount; ++i) {
        LightData light = gLights[i];
        if (light.intensity <= 0.0) {
            continue;
        }
        if (light.lightingMask != 0 && (light.lightingMask & (1u << lightingId)) == 0) {
            continue;
        }

        float3 L = float3(0.0, 1.0, 0.0);
        float  attenuation = 1.0;

        if (light.type == 0) {
            L = normalize(-light.direction);
        } else {
            float3 toLight = light.position - worldPos;
            float  distSq  = dot(toLight, toLight);
            float  dist    = sqrt(max(distSq, 1e-6));
            L = toLight / dist;

            float ratio  = saturate(dist / max(light.range, 0.01));
            float window = pow(saturate(1.0 - pow(ratio, 4.0)), 2.0);
            attenuation = window / (distSq + 1.0);

            if (light.type == 2) {
                float cosAngle = dot(-L, normalize(light.direction));
                float spotAtten = smoothstep(light.outerCos, light.innerCos, cosAngle);
                attenuation *= spotAtten;
            }
        }

        if (attenuation <= 0.0) {
            continue;
        }

        // 2.5D: キャラクター (LightingID == 1) のライト仰角を寝かせる補正
        if (lightingId == 1u && gToonBlend > 0.0) {
            L.y *= lerp(1.0, gCharaLightPitchScale, gToonBlend);
            L = normalize(L);
        }

        float NdotL = max(dot(N, L), 0.0);
        if (NdotL <= 0.0 && gToonBlend <= 0.0) {
            continue;
        }

        float3 H     = normalize(V + L);
        float  NdotH = max(dot(N, H), 0.0);
        float  HdotV = max(dot(H, V), 0.0);

        float  D = DistributionGGX(NdotH, roughness);
        float  G = GeometrySmith(NdotV, NdotL, roughness);
        float3 F = FresnelSchlick(HdotV, F0);

        float3 specular = (NdotL > 0.0) ? ((D * G * F) / max(4.0 * NdotV * NdotL, 1e-4)) : float3(0.0, 0.0, 0.0);
        float3 kD       = (1.0 - F) * (1.0 - metallic);
        float3 diffuse  = kD * albedo / PI;

        float shadow = (light.shadowIndex >= 0) ? ComputeShadowFactor(worldPos, N) : 1.0;

        // 2.5D: Diffuse のみ階調化カーブ＋影色ティントを適用し、Specular は PBR を維持
        float  toonStep    = smoothstep(gToonThreshold - gToonSoftness, gToonThreshold + gToonSoftness, NdotL);
        float  toonShadow  = lerp(gToonShadowFloor, 1.0, shadow);
        float3 toonLit     = lerp(gToonShadowTint * gToonShadowFloor, float3(1.0, 1.0, 1.0), toonStep * toonShadow);
        float3 diffWeight  = lerp(float3(NdotL * shadow, NdotL * shadow, NdotL * shadow), toonLit, gToonBlend);

        float3 lightRadiance = light.color * light.intensity * attenuation;
        directTotal += (diffuse * diffWeight + specular * (NdotL * shadow)) * lightRadiance;
    }

    // Split-Sum IBL
    float3 F_ibl = FresnelSchlickRoughness(NdotV, F0, roughness);
    float3 kD_ibl = (1.0 - F_ibl) * (1.0 - metallic);

    float3 irradiance = gIrradianceMap.SampleLevel(gLinearClamp, N, 0).rgb;
    float3 diffuseIBL = kD_ibl * irradiance * albedo;

    // 2.5D: 間接光 Diffuse の彩度調整＋SSAO 影色マスク
    float ao = (gSsaoEnabled != 0) ? gSsaoMap.Load(texCoord) : 1.0;
    if (gToonBlend > 0.0) {
        float3 satDiffuse = AdjustSaturation(diffuseIBL, gToonIndirectSat);
        float3 aoTinted   = lerp(satDiffuse * gToonShadowTint, satDiffuse, ao);
        diffuseIBL = lerp(diffuseIBL * ao, aoTinted, gToonBlend);
    } else {
        diffuseIBL *= ao;
    }

    float3 R = reflect(-V, N);
    float3 prefiltered = gPrefilterMap.SampleLevel(gLinearClamp, R, roughness * gMaxPrefilterLod).rgb;
    float2 brdf = gBrdfLut.SampleLevel(gLinearClamp, float2(NdotV, roughness), 0).rg;
    float3 specularIBL = prefiltered * (F_ibl * brdf.x + brdf.y) * ao;

    float3 ambient = (diffuseIBL + specularIBL) * gIblIntensity;

    return float4(directTotal + ambient, 1.0);
}
