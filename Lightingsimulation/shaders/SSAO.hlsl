cbuffer SsaoCB : register(b0) {
    float4x4 gView;
    float4x4 gProj;
    float4x4 gInvProj;
    float4   gSamples[16];
    float2   gNoiseScale;
    float    gRadius;
    float    gBias;
    float    gPower;
    float3   gPad;
};

Texture2D<float>  gDepth           : register(t0);
Texture2D<float4> gNormalRoughness : register(t1);
Texture2D<float4> gNoiseTex        : register(t2);
Texture2D<float>  gSsaoRaw         : register(t3);

SamplerState gPointClamp : register(s0);
SamplerState gPointWrap  : register(s1);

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

float PSSsao(VSOutput input) : SV_Target0 {
    int3 texCoord = int3(input.position.xy, 0);
    float depth   = gDepth.Load(texCoord);
    if (depth >= 0.99999) {
        return 1.0;
    }

    float3 viewPos    = ReconstructViewPos(input.uv, depth);
    float3 worldNorm  = normalize(gNormalRoughness.Load(texCoord).rgb);
    float3 viewNormal = normalize(mul((float3x3)gView, worldNorm));

    float3 randomVec = gNoiseTex.SampleLevel(gPointWrap, input.uv * gNoiseScale, 0).xyz;
    float3 tangent   = normalize(randomVec - viewNormal * dot(randomVec, viewNormal));
    float3 bitangent = cross(viewNormal, tangent);

    float occlusion = 0.0;
    [unroll]
    for (int i = 0; i < 16; ++i) {
        float3 k         = gSamples[i].xyz;
        float3 sampleDir = tangent * k.x + bitangent * k.y + viewNormal * k.z;
        float3 samplePos = viewPos + sampleDir * gRadius;

        float4 offset   = mul(gProj, float4(samplePos, 1.0));
        float2 sampleUv = (offset.xy / offset.w) * float2(0.5, -0.5) + 0.5;

        if (sampleUv.x < 0.0 || sampleUv.x > 1.0 || sampleUv.y < 0.0 || sampleUv.y > 1.0) {
            continue;
        }

        float  sampleDepth   = gDepth.SampleLevel(gPointClamp, sampleUv, 0);
        float3 sampleViewPos = ReconstructViewPos(sampleUv, sampleDepth);

        float rangeCheck = smoothstep(0.0, 1.0, gRadius / max(abs(viewPos.z - sampleViewPos.z), 1e-4));
        if (sampleViewPos.z <= samplePos.z - gBias) {
            occlusion += rangeCheck;
        }
    }

    float ao = 1.0 - (occlusion / 16.0);
    return pow(saturate(ao), gPower);
}

float PSBlur(VSOutput input) : SV_Target0 {
    int3 centerCoord = int3(input.position.xy, 0);
    float centerDepth = gDepth.Load(centerCoord);
    if (centerDepth >= 0.99999) {
        return 1.0;
    }

    float3 centerNormal = normalize(gNormalRoughness.Load(centerCoord).rgb);

    uint w, h;
    gSsaoRaw.GetDimensions(w, h);
    int2 maxCoord = int2((int)w - 1, (int)h - 1);

    float result    = 0.0;
    float weightSum = 0.0;

    [unroll]
    for (int y = -2; y <= 2; ++y) {
        [unroll]
        for (int x = -2; x <= 2; ++x) {
            int2   sampleCoord = clamp(centerCoord.xy + int2(x, y), int2(0, 0), maxCoord);
            float  sampleAo    = gSsaoRaw.Load(int3(sampleCoord, 0));
            float  sampleDepth = gDepth.Load(int3(sampleCoord, 0));
            float3 sampleNorm  = normalize(gNormalRoughness.Load(int3(sampleCoord, 0)).rgb);

            float depthDiff   = abs(centerDepth - sampleDepth) * 100.0;
            float depthWeight = exp(-depthDiff * depthDiff);
            float normWeight  = pow(saturate(dot(centerNormal, sampleNorm)), 8.0);
            float weight      = depthWeight * normWeight;

            result    += sampleAo * weight;
            weightSum += weight;
        }
    }

    return (weightSum > 1e-5) ? (result / weightSum) : gSsaoRaw.Load(centerCoord);
}
