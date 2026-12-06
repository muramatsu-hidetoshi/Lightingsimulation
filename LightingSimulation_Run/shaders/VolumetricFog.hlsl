struct LightData {
    float3 position;
    uint   type;         // 0: Directional, 1: Point, 2: Spot, 3: AreaRect, 4: Tube, 5: Hemisphere, 6: Projector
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

cbuffer FogCB : register(b0) {
    float4x4 gInvViewProj;
    float4x4 gLightViewProj;
    float4x4 gShadowViewProjs[20];
    float3   gCameraPos;
    float    gDensity;
    float3   gSunDir;
    float    gScattering;
    float3   gSunColor;
    float    gAnisotropy;
    float3   gFogColor;
    float    gHeightFalloff;
    float    gBaseHeight;
    float    gMaxDistance;
    int      gSteps;
    uint     gLightCount;
    float2   gTexelSize;
    int      gShadowEnabled;
    int      gSunShadowIndex;
};

Texture2D<float>            gDepth     : register(t0);
Texture2DArray<float>       gShadowMap : register(t1);
StructuredBuffer<LightData> gLights    : register(t2);
Texture2D<float4>           gFogTex    : register(t3);
Texture2D<float4>           gSceneHdr  : register(t4);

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

float3 ReconstructWorldPos(float2 uv, float depth) {
    float2 ndc = uv * float2(2.0, -2.0) + float2(-1.0, 1.0);
    float4 world = mul(gInvViewProj, float4(ndc, depth, 1.0));
    return world.xyz / world.w;
}

float PhaseHG(float cosTheta, float g) {
    float g2 = g * g;
    return (1.0 - g2) / (4.0 * 3.14159265 * pow(max(1.0 + g2 - 2.0 * g * cosTheta, 1e-4), 1.5));
}

float SampleSunShadow(float3 worldPos) {
    if (gShadowEnabled == 0 || gSunShadowIndex < 0) {
        return 1.0;
    }
    float4 lightClip = mul(gLightViewProj, float4(worldPos, 1.0));
    float3 ndc = lightClip.xyz / lightClip.w;
    float2 shadowUv = ndc.xy * float2(0.5, -0.5) + 0.5;
    if (shadowUv.x < 0.0 || shadowUv.x > 1.0 || shadowUv.y < 0.0 || shadowUv.y > 1.0 || ndc.z < 0.0 || ndc.z > 1.0) {
        return 1.0;
    }
    return gShadowMap.SampleCmpLevelZero(gShadowSampler, float3(shadowUv, float(gSunShadowIndex)), ndc.z - 0.002);
}

int SelectPointShadowFace(float3 dir) {
    float3 a = abs(dir);
    if (a.x >= a.y && a.x >= a.z) {
        return (dir.x >= 0.0) ? 0 : 1;
    }
    if (a.y >= a.x && a.y >= a.z) {
        return (dir.y >= 0.0) ? 2 : 3;
    }
    return (dir.z >= 0.0) ? 4 : 5;
}

float SampleLightShadow(float3 worldPos, LightData l) {
    if (gShadowEnabled == 0 || l.shadowIndex < 0 || l.shadowIndex >= 20) {
        return 1.0;
    }
    int sliceIdx = l.shadowIndex;
    if (l.type == 1u || l.type == 8u) {
        sliceIdx += SelectPointShadowFace(worldPos - l.position);
    }
    if (sliceIdx < 0 || sliceIdx >= 20) {
        return 1.0;
    }
    float4 lightClip = mul(gShadowViewProjs[sliceIdx], float4(worldPos, 1.0));
    if (lightClip.w <= 1e-5) {
        return 1.0;
    }
    float3 ndc      = lightClip.xyz / lightClip.w;
    float2 shadowUv = ndc.xy * float2(0.5, -0.5) + 0.5;
    if (shadowUv.x < 0.0 || shadowUv.x > 1.0 || shadowUv.y < 0.0 || shadowUv.y > 1.0 ||
        ndc.z < 0.0 || ndc.z > 1.0) {
        return 1.0;
    }
    return gShadowMap.SampleCmpLevelZero(gShadowSampler, float3(shadowUv, float(sliceIdx)), ndc.z - 0.0015);
}

float4 PSRayMarch(VSOutput input) : SV_Target0 {
    float depth = gDepth.SampleLevel(gLinearClamp, input.uv, 0);
    float3 worldPos = ReconstructWorldPos(input.uv, depth);

    float3 rayVec  = worldPos - gCameraPos;
    float  rayDist = length(rayVec);
    float3 rayDir  = rayVec / max(rayDist, 1e-5);

    float marchDist = min(rayDist, gMaxDistance);
    int   steps     = clamp(gSteps, 8, 64);
    float stepSize  = marchDist / float(steps);

    // Interleaved Gradient Noise でレイマーチの開始位置をジッターし縞模様を防ぐ
    float jitter = frac(52.9829189 * frac(dot(input.position.xy, float2(0.06711056, 0.00583715))));

    float3 sunL     = normalize(-gSunDir);
    float  sunPhase = PhaseHG(dot(rayDir, sunL), gAnisotropy);

    float3 accumLight    = float3(0.0, 0.0, 0.0);
    float  transmittance = 1.0;

    uint pointSpotCount = min(gLightCount, 16u);

    for (int i = 0; i < steps; ++i) {
        float  t   = (float(i) + jitter) * stepSize;
        float3 pos = gCameraPos + rayDir * t;

        float h            = max(pos.y - gBaseHeight, 0.0);
        float localDensity = gDensity * exp(-gHeightFalloff * h);
        if (localDensity <= 1e-6) {
            continue;
        }

        // 1. 太陽光（ShadowMap 連動のゴッドレイ）＋ 環境フォグ
        float  sunShadow = SampleSunShadow(pos);
        float3 stepLight = gSunColor * (sunShadow * sunPhase) + gFogColor * 0.15;

        // 2. シーン内の Point / Spot / Projector / Sphere / IES ライトによる霧散乱
        for (uint li = 0u; li < pointSpotCount; ++li) {
            LightData l = gLights[li];
            if (l.type != 1u && l.type != 2u && l.type != 6u && l.type != 8u && l.type != 10u) {
                continue;
            }
            float3 toLight = l.position - pos;
            float  distSq  = dot(toLight, toLight);
            float  dist    = sqrt(max(distSq, 1e-6));
            if (dist >= l.range) {
                continue;
            }
            float3 L = toLight / dist;

            float ratio  = saturate(dist / max(l.range, 0.01));
            float window = pow(saturate(1.0 - pow(ratio, 4.0)), 2.0);
            float atten  = window / (distSq + 1.0);

            if (l.type == 2u || l.type == 6u) {
                float3 lDir     = normalize(l.direction);
                float  cosAngle = dot(-L, lDir);
                atten *= smoothstep(l.outerCos, l.innerCos, cosAngle);
            }
            if (atten <= 1e-5) {
                continue;
            }

            float p           = PhaseHG(dot(rayDir, L), gAnisotropy * 0.75);
            float lightShadow = SampleLightShadow(pos, l);
            stepLight += l.color * (l.intensity * atten * p * lightShadow);
        }

        float stepExtinction = localDensity * stepSize;
        float stepTrans      = exp(-stepExtinction);
        accumLight    += transmittance * stepLight * gScattering * (1.0 - stepTrans);
        transmittance *= stepTrans;

        if (transmittance < 0.01) {
            break;
        }
    }

    return float4(accumLight, transmittance);
}

float4 BilateralBlur(float2 uv, float2 dir) {
    static const float weights[4] = { 0.3125, 0.234375, 0.09375, 0.015625 };
    float centerDepth = gDepth.SampleLevel(gLinearClamp, uv, 0);
    float4 sum        = gFogTex.SampleLevel(gLinearClamp, uv, 0) * weights[0];
    float  totalW     = weights[0];

    [unroll]
    for (int i = 1; i < 4; ++i) {
        float2 off = dir * gTexelSize * float(i);

        float2 uvP = uv + off;
        float  dP  = gDepth.SampleLevel(gLinearClamp, uvP, 0);
        float  wP  = weights[i] * exp(-abs(centerDepth - dP) * 200.0);
        sum    += gFogTex.SampleLevel(gLinearClamp, uvP, 0) * wP;
        totalW += wP;

        float2 uvN = uv - off;
        float  dN  = gDepth.SampleLevel(gLinearClamp, uvN, 0);
        float  wN  = weights[i] * exp(-abs(centerDepth - dN) * 200.0);
        sum    += gFogTex.SampleLevel(gLinearClamp, uvN, 0) * wN;
        totalW += wN;
    }

    return sum / max(totalW, 1e-5);
}

float4 PSBlurH(VSOutput input) : SV_Target0 {
    return BilateralBlur(input.uv, float2(1.0, 0.0));
}

float4 PSBlurV(VSOutput input) : SV_Target0 {
    return BilateralBlur(input.uv, float2(0.0, 1.0));
}

float4 PSComposite(VSOutput input) : SV_Target0 {
    float4 scene = gSceneHdr.SampleLevel(gLinearClamp, input.uv, 0);
    float4 fog   = gFogTex.SampleLevel(gLinearClamp, input.uv, 0);
    return float4(scene.rgb * fog.a + fog.rgb, scene.a);
}
