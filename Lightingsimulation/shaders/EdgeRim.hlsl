cbuffer EdgeRimCB : register(b0) {
    float4x4 gView;
    float4x4 gInvProj;
    float2   gScreenSize;
    float    gOutlineThickness;
    float    gOutlineDepthThreshold;
    float    gOutlineNormalThreshold;
    int      gOutlineEnabled;
    float    gRimOffsetPx;
    float    gRimDepthThreshold;
    float3   gOutlineColor;
    float    gRimIntensity;
    float3   gRimColor;
    int      gRimEnabled;
    float3   gMainLightDir;
    float    gPad;
};

Texture2D<float4> gHdrInput        : register(t0);
Texture2D<float>  gDepth           : register(t1);
Texture2D<float4> gNormalRoughness : register(t2);
Texture2D<uint4>  gIds             : register(t3);

SamplerState gPointClamp : register(s0);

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

float GetLinearDepth(float2 uv) {
    float d = gDepth.SampleLevel(gPointClamp, saturate(uv), 0);
    if (d >= 0.99999) {
        return 1000.0;
    }
    float2 ndc     = uv * float2(2.0, -2.0) + float2(-1.0, 1.0);
    float4 clipPos = float4(ndc, d, 1.0);
    float4 viewPos = mul(gInvProj, clipPos);
    return viewPos.z / viewPos.w;
}

float4 PSMain(VSOutput input) : SV_Target0 {
    int3   texCoord  = int3(input.position.xy, 0);
    float4 baseColor = gHdrInput.Load(texCoord);
    uint   mask      = gIds.Load(texCoord).b; // OutlineMask (RT2.b)

    if (mask == 0u) {
        return baseColor;
    }

    float2 texelSize = 1.0 / max(gScreenSize, float2(1.0, 1.0));
    float  centerZ   = GetLinearDepth(input.uv);
    float3 centerN   = normalize(gNormalRoughness.Load(texCoord).rgb);
    float3 color     = baseColor.rgb;

    // 1. スクリーンスペース・リムライト（輪郭内側に HDR 加算）
    if (gRimEnabled != 0 && centerZ < 999.0) {
        float3 toLightWorld = normalize(-gMainLightDir);
        float3 toLightView  = mul((float3x3)gView, toLightWorld);
        float2 dir2D        = float2(toLightView.x, -toLightView.y);
        float  len2D        = length(dir2D);
        float2 offsetUv     = (len2D > 1e-4) ? (dir2D / len2D) : float2(1.0, 0.0);

        float  sampleZ   = GetLinearDepth(input.uv + offsetUv * gRimOffsetPx * texelSize);
        float  depthDiff = sampleZ - centerZ;
        float  rimMask   = smoothstep(gRimDepthThreshold, gRimDepthThreshold * 2.0, depthDiff);
        float  lightSide = saturate(dot(centerN, toLightWorld) * 0.5 + 0.5);

        color += gRimColor * gRimIntensity * rimMask * lightSide;
    }

    // 2. アウトライン（リニア深度＋法線エッジ検出）
    if (gOutlineEnabled != 0) {
        float2 off = gOutlineThickness * texelSize;
        float2 offsets[4] = {
            float2( off.x,  0.0),
            float2(-off.x,  0.0),
            float2( 0.0,  off.y),
            float2( 0.0, -off.y)
        };

        float maxDepthDiff  = 0.0;
        float maxNormalDiff = 0.0;
        [unroll]
        for (int i = 0; i < 4; ++i) {
            float2 uv = saturate(input.uv + offsets[i]);
            float  nz = GetLinearDepth(uv);
            float3 nn = normalize(gNormalRoughness.SampleLevel(gPointClamp, uv, 0).rgb);

            maxDepthDiff  = max(maxDepthDiff, abs(centerZ - nz));
            maxNormalDiff = max(maxNormalDiff, 1.0 - saturate(dot(centerN, nn)));
        }

        float depthEdge  = smoothstep(gOutlineDepthThreshold, gOutlineDepthThreshold * 2.0, maxDepthDiff);
        float normalEdge = smoothstep(gOutlineNormalThreshold, gOutlineNormalThreshold + 0.25, maxNormalDiff);
        float edge       = saturate(max(depthEdge, normalEdge));

        color = lerp(color, gOutlineColor, edge);
    }

    return float4(color, baseColor.a);
}
