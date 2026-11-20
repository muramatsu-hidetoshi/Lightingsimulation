cbuffer BloomCB : register(b0) {
    float2 gTexelSize;
    float  gThreshold;
    float  gBloomIntensity;
    float  gDiffusionIntensity;
    float3 gPad;
};

Texture2D<float4> gInputTex : register(t0);
Texture2D<float4> gBlurTex  : register(t1);

SamplerState gLinearClamp : register(s0);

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

float4 PSDownsample(VSOutput input) : SV_Target0 {
    float2 o = gTexelSize * 0.5;
    float3 c =
        gInputTex.SampleLevel(gLinearClamp, input.uv + float2(-o.x, -o.y), 0).rgb +
        gInputTex.SampleLevel(gLinearClamp, input.uv + float2( o.x, -o.y), 0).rgb +
        gInputTex.SampleLevel(gLinearClamp, input.uv + float2(-o.x,  o.y), 0).rgb +
        gInputTex.SampleLevel(gLinearClamp, input.uv + float2( o.x,  o.y), 0).rgb;
    return float4(c * 0.25, 1.0);
}

static const float kWeights[5] = { 0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216 };

float4 BlurPass(float2 uv, float2 stepDir) {
    float3 result = gInputTex.SampleLevel(gLinearClamp, uv, 0).rgb * kWeights[0];
    [unroll]
    for (int i = 1; i < 5; ++i) {
        float2 off = stepDir * (float(i) * 1.5);
        result += gInputTex.SampleLevel(gLinearClamp, uv + off, 0).rgb * kWeights[i];
        result += gInputTex.SampleLevel(gLinearClamp, uv - off, 0).rgb * kWeights[i];
    }
    return float4(result, 1.0);
}

float4 PSBlurH(VSOutput input) : SV_Target0 {
    return BlurPass(input.uv, float2(gTexelSize.x, 0.0));
}

float4 PSBlurV(VSOutput input) : SV_Target0 {
    return BlurPass(input.uv, float2(0.0, gTexelSize.y));
}

float4 PSComposite(VSOutput input) : SV_Target0 {
    int3   texCoord = int3(input.position.xy, 0);
    float4 base     = gInputTex.Load(texCoord);
    float3 blur     = gBlurTex.SampleLevel(gLinearClamp, input.uv, 0).rgb;

    float3 color = base.rgb;

    // 1. ディフュージョンフィルター（HDR安全 Screen 合成）
    if (gDiffusionIntensity > 0.0) {
        float3 baseSat  = saturate(color);
        float3 baseOver = color - baseSat;
        float3 diffSat  = saturate(blur * gDiffusionIntensity);
        color = baseOver + (1.0 - (1.0 - baseSat) * (1.0 - diffSat));
    }

    // 2. Bloom（閾値以上の高輝度成分を加算）
    if (gBloomIntensity > 0.0) {
        float3 bright = max(blur - gThreshold, 0.0);
        color += bright * gBloomIntensity;
    }

    return float4(color, base.a);
}
