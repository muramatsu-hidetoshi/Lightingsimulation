cbuffer ToneMapCB : register(b0) {
    int   gDebugViewMode; // 0: Final, 1: Albedo, 2: Normal, 3: Roughness, 4: Metallic, 5: Depth, 6: ShadowMap, 7: SSAO
    float gExposure;
    float2 gPad;
};

Texture2D<float4> gHdrInput        : register(t0);
Texture2D<float4> gAlbedoMetallic  : register(t1);
Texture2D<float4> gNormalRoughness : register(t2);
Texture2D<float>  gDepth           : register(t3);
Texture2D<float>  gShadowMap       : register(t4);
Texture2D<float>  gSsaoMap         : register(t5);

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

float3 ACESFilm(float3 x) {
    float a = 2.51;
    float b = 0.03;
    float c = 2.43;
    float d = 0.59;
    float e = 0.14;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

float3 LinearToSRGB(float3 color) {
    return pow(max(color, 0.0), 1.0 / 2.2);
}

float4 PSMain(VSOutput input) : SV_Target0 {
    int3 texCoord = int3(input.position.xy, 0);

    if (gDebugViewMode == 1) {
        return float4(LinearToSRGB(gAlbedoMetallic.Load(texCoord).rgb), 1.0);
    }
    if (gDebugViewMode == 2) {
        float3 n = gNormalRoughness.Load(texCoord).rgb * 0.5 + 0.5;
        return float4(n, 1.0);
    }
    if (gDebugViewMode == 3) {
        float r = gNormalRoughness.Load(texCoord).a;
        return float4(r, r, r, 1.0);
    }
    if (gDebugViewMode == 4) {
        float m = gAlbedoMetallic.Load(texCoord).a;
        return float4(m, m, m, 1.0);
    }
    if (gDebugViewMode == 5) {
        float d = gDepth.Load(texCoord);
        float vis = pow(saturate(d), 16.0);
        return float4(vis, vis, vis, 1.0);
    }
    if (gDebugViewMode == 6) {
        uint w, h;
        gShadowMap.GetDimensions(w, h);
        int3 shadowCoord = int3(input.uv * float2(w, h), 0);
        float sd = gShadowMap.Load(shadowCoord);
        return float4(sd, sd, sd, 1.0);
    }
    if (gDebugViewMode == 7) {
        float ao = gSsaoMap.Load(texCoord);
        return float4(ao, ao, ao, 1.0);
    }

    float3 hdr = gHdrInput.Load(texCoord).rgb * gExposure;
    float3 mapped = ACESFilm(hdr);
    return float4(LinearToSRGB(mapped), 1.0);
}
