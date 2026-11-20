cbuffer SsrCB : register(b0) {
    float4x4 gView;
    float4x4 gProj;
    float4x4 gInvProj;
    float2   gScreenSize;
    float    gMaxDistance;
    float    gStepSize;
    float    gThickness;
    float    gMaxRoughness;
    float    gIntensity;
    float    gPad;
};

Texture2D<float4> gHdrInput        : register(t0);
Texture2D<float>  gDepth           : register(t1);
Texture2D<float4> gNormalRoughness : register(t2);
Texture2D<float4> gAlbedoMetallic  : register(t3);

SamplerState gLinearClamp : register(s0);
SamplerState gPointClamp  : register(s1);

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

float3 ReconstructViewPos(float2 uv, float depth) {
    float2 ndc     = uv * float2(2.0, -2.0) + float2(-1.0, 1.0);
    float4 clipPos = float4(ndc, depth, 1.0);
    float4 viewPos = mul(gInvProj, clipPos);
    return viewPos.xyz / viewPos.w;
}

float2 ProjectViewToUv(float3 viewPos) {
    float4 clipPos = mul(gProj, float4(viewPos, 1.0));
    float2 ndc     = clipPos.xy / clipPos.w;
    return ndc * float2(0.5, -0.5) + 0.5;
}

float3 FresnelSchlick(float cosTheta, float3 F0) {
    return F0 + (1.0 - F0) * pow(saturate(1.0 - cosTheta), 5.0);
}

// ピクセル座標に基づく Interleaved Gradient Noise (0..1)
float InterleavedGradientNoise(float2 pos) {
    return frac(52.9829189 * frac(dot(pos, float2(0.06711056, 0.00583715))));
}

float4 PSMain(VSOutput input) : SV_Target0 {
    int3   texCoord  = int3(input.position.xy, 0);
    float4 baseColor = gHdrInput.Load(texCoord);

    float depth = gDepth.Load(texCoord);
    if (depth >= 0.99999) {
        return baseColor;
    }

    float4 rt1       = gNormalRoughness.Load(texCoord);
    float  roughness = clamp(rt1.a, 0.04, 1.0);
    if (roughness > gMaxRoughness || gIntensity <= 0.0) {
        return baseColor;
    }

    float3 viewPos    = ReconstructViewPos(input.uv, depth);
    float3 worldNorm  = normalize(rt1.rgb);
    float3 viewNormal = normalize(mul((float3x3)gView, worldNorm));

    float3 viewDir    = normalize(viewPos);
    float3 reflectDir = normalize(reflect(viewDir, viewNormal));

    float dirFade = saturate(reflectDir.z + 0.35);
    if (dirFade <= 0.0) {
        return baseColor;
    }

    // 輪切り(バンディング)防止のためのジッターと、距離比例の法線バイアスによる自己交差防止
    float  jitter     = InterleavedGradientNoise(input.position.xy);
    float  normalBias = max(0.025, abs(viewPos.z) * 0.005);
    float3 startPos   = viewPos + viewNormal * normalBias;
    float3 prevPos    = startPos;
    float3 rayPos     = startPos + reflectDir * (gStepSize * (0.3 + 0.7 * jitter));

    bool   hit      = false;
    float2 hitUv    = float2(0.0, 0.0);
    float  traveled = gStepSize;
    bool   wasFront = false;

    static const int MAX_STEPS = 64;
    [loop]
    for (int i = 0; i < MAX_STEPS; ++i) {
        if (traveled > gMaxDistance || rayPos.z <= 0.05) {
            break;
        }

        float2 rayUv = ProjectViewToUv(rayPos);
        if (rayUv.x < 0.0 || rayUv.x > 1.0 || rayUv.y < 0.0 || rayUv.y > 1.0) {
            break;
        }

        float sceneDepth = gDepth.SampleLevel(gPointClamp, rayUv, 0);
        if (sceneDepth < 0.99999) {
            float3 sceneViewPos = ReconstructViewPos(rayUv, sceneDepth);
            float  depthDiff    = rayPos.z - sceneViewPos.z;

            // 手前から奥へ貫通した瞬間のみヒットと判定（最初から裏側にある床/自身への誤ヒットを防止）
            if (depthDiff <= 0.0) {
                wasFront = true;
            } else if (wasFront && depthDiff < gThickness) {
                hit   = true;
                hitUv = rayUv;
                break;
            }
        } else {
            wasFront = true;
        }

        prevPos   = rayPos;
        rayPos   += reflectDir * gStepSize;
        traveled += gStepSize;
    }

    if (!hit) {
        return baseColor;
    }

    // バイナリサーチによる交点精度向上
    float3 lo = prevPos;
    float3 hi = rayPos;
    [unroll]
    for (int b = 0; b < 5; ++b) {
        float3 mid    = 0.5 * (lo + hi);
        float2 midUv  = ProjectViewToUv(mid);
        if (midUv.x < 0.0 || midUv.x > 1.0 || midUv.y < 0.0 || midUv.y > 1.0) {
            break;
        }
        float midDepth = gDepth.SampleLevel(gPointClamp, midUv, 0);
        if (midDepth >= 0.99999) {
            lo = mid;
            continue;
        }
        float3 midScene = ReconstructViewPos(midUv, midDepth);
        if (mid.z - midScene.z > 0.0) {
            hi    = mid;
            hitUv = midUv;
        } else {
            lo = mid;
        }
    }

    // 画面端フェード
    float edgeFade =
        smoothstep(0.0, 0.08, hitUv.x) * smoothstep(1.0, 0.92, hitUv.x) *
        smoothstep(0.0, 0.08, hitUv.y) * smoothstep(1.0, 0.92, hitUv.y);

    float4 rt0      = gAlbedoMetallic.Load(texCoord);
    float3 albedo   = rt0.rgb;
    float  metallic = saturate(rt0.a);
    float3 F0       = lerp(float3(0.04, 0.04, 0.04), albedo, metallic);
    float  NdotV    = saturate(dot(-viewDir, viewNormal));
    float3 F        = FresnelSchlick(NdotV, F0);

    float  roughFade = 1.0 - saturate(roughness / max(gMaxRoughness, 0.01));

    // Roughness とジッターに応じた 4-tap サンプリングで輪切り・粒状感を滑らかにする
    float2 texelSize = 1.0 / max(gScreenSize, float2(1.0, 1.0));
    float  blurScale = lerp(0.5, 2.5, roughness);
    float3 ssrColor  = (
        gHdrInput.SampleLevel(gLinearClamp, hitUv + float2(-blurScale, -blurScale) * texelSize, 0).rgb +
        gHdrInput.SampleLevel(gLinearClamp, hitUv + float2( blurScale, -blurScale) * texelSize, 0).rgb +
        gHdrInput.SampleLevel(gLinearClamp, hitUv + float2(-blurScale,  blurScale) * texelSize, 0).rgb +
        gHdrInput.SampleLevel(gLinearClamp, hitUv + float2( blurScale,  blurScale) * texelSize, 0).rgb
    ) * 0.25;

    float3 weight = saturate(F * roughFade * edgeFade * dirFade * gIntensity);
    return float4(lerp(baseColor.rgb, ssrColor, weight), baseColor.a);
}
