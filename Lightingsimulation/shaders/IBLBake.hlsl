static const float PI = 3.14159265359;

cbuffer BakeCB : register(b0) {
    uint   gSize;
    float  gRoughness;
    float2 gPad;
    float3 gSunDir;
    float  gPad2;
};

TextureCube<float4>    gEnvMap      : register(t0);
Texture2D<float4>      gEquirectMap : register(t1);
SamplerState           gLinearClamp : register(s0);

RWTexture2DArray<float4> gOutCube : register(u0);
RWTexture2D<float2>      gOutLut  : register(u1);

float3 CubeUVToDir(uint face, float2 uv) {
    float3 dir = float3(0.0, 0.0, 1.0);
    if (face == 0)      dir = float3( 1.0, -uv.y, -uv.x);
    else if (face == 1) dir = float3(-1.0, -uv.y,  uv.x);
    else if (face == 2) dir = float3( uv.x,  1.0,  uv.y);
    else if (face == 3) dir = float3( uv.x, -1.0, -uv.y);
    else if (face == 4) dir = float3( uv.x, -uv.y,  1.0);
    else                dir = float3(-uv.x, -uv.y, -1.0);
    return normalize(dir);
}

float RadicalInverse_VdC(uint bits) {
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return float(bits) * 2.3283064365386963e-10;
}

float2 Hammersley(uint i, uint N) {
    return float2(float(i) / float(N), RadicalInverse_VdC(i));
}

float3 ImportanceSampleGGX(float2 Xi, float3 N, float roughness) {
    float a = roughness * roughness;
    float phi = 2.0 * PI * Xi.x;
    float cosTheta = sqrt((1.0 - Xi.y) / (1.0 + (a * a - 1.0) * Xi.y));
    float sinTheta = sqrt(max(1.0 - cosTheta * cosTheta, 0.0));

    float3 H;
    H.x = cos(phi) * sinTheta;
    H.y = sin(phi) * sinTheta;
    H.z = cosTheta;

    float3 up        = abs(N.z) < 0.999 ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0);
    float3 tangent   = normalize(cross(up, N));
    float3 bitangent = cross(N, tangent);

    return normalize(tangent * H.x + bitangent * H.y + N * H.z);
}

float GeometrySchlickGGX_IBL(float NdotV, float roughness) {
    float a = roughness;
    float k = (a * a) / 2.0;
    return NdotV / max(NdotV * (1.0 - k) + k, 1e-5);
}

float GeometrySmith_IBL(float3 N, float3 V, float3 L, float roughness) {
    float NdotV = max(dot(N, V), 0.0);
    float NdotL = max(dot(N, L), 0.0);
    return GeometrySchlickGGX_IBL(NdotV, roughness) * GeometrySchlickGGX_IBL(NdotL, roughness);
}

float2 SampleSphericalMap(float3 v) {
    float2 uv = float2(atan2(v.z, v.x), asin(clamp(v.y, -1.0, 1.0)));
    uv *= float2(0.15915494, -0.31830989); // 1/(2*PI), -1/PI
    uv += 0.5;
    return uv;
}

// 0. Equirectangular HDR -> Cubemap 変換
[numthreads(8, 8, 1)]
void CSEquirectToCube(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= gSize || dtid.y >= gSize || dtid.z >= 6) return;

    float2 uv  = (float2(dtid.xy) + 0.5) / float(gSize) * 2.0 - 1.0;
    float3 dir = CubeUVToDir(dtid.z, uv);
    float2 equirectUv = SampleSphericalMap(dir);

    float3 col = gEquirectMap.SampleLevel(gLinearClamp, equirectUv, 0).rgb;
    if (any(isnan(col)) || any(isinf(col))) {
        col = float3(0.0, 0.0, 0.0);
    }
    col = clamp(col, 0.0, 100.0);
    gOutCube[dtid] = float4(col, 1.0);
}

// 1. プロシージャル HDR 環境マップ生成
[numthreads(8, 8, 1)]
void CSGenerateEnvCube(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= gSize || dtid.y >= gSize || dtid.z >= 6) return;

    float2 uv  = (float2(dtid.xy) + 0.5) / float(gSize) * 2.0 - 1.0;
    float3 dir = CubeUVToDir(dtid.z, uv);

    float3 skyTop     = float3(0.12, 0.30, 0.65);
    float3 skyHorizon = float3(0.55, 0.72, 0.90);
    float3 groundCol  = float3(0.10, 0.09, 0.08);

    float3 col;
    if (dir.y >= 0.0) {
        col = lerp(skyHorizon, skyTop, pow(saturate(dir.y), 0.55));
    } else {
        col = lerp(skyHorizon * 0.45, groundCol, pow(saturate(-dir.y), 0.4));
    }

    // 太陽ハイライト (HDR)
    float sunDot = saturate(dot(dir, normalize(-gSunDir)));
    col += float3(1.0, 0.95, 0.85) * (pow(sunDot, 256.0) * 18.0 + pow(sunDot, 16.0) * 0.6);

    gOutCube[dtid] = float4(col, 1.0);
}

// 2. Irradiance Map 生成
[numthreads(8, 8, 1)]
void CSGenerateIrradiance(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= gSize || dtid.y >= gSize || dtid.z >= 6) return;

    float2 uv = (float2(dtid.xy) + 0.5) / float(gSize) * 2.0 - 1.0;
    float3 N  = CubeUVToDir(dtid.z, uv);

    float3 up    = abs(N.z) < 0.999 ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0);
    float3 right = normalize(cross(up, N));
    up           = cross(N, right);

    float3 irradiance = float3(0.0, 0.0, 0.0);
    float  sampleDelta = 0.06;
    float  nrSamples = 0.0;

    for (float phi = 0.0; phi < 2.0 * PI; phi += sampleDelta) {
        for (float theta = 0.0; theta < 0.5 * PI; theta += sampleDelta) {
            float3 tangentSample = float3(sin(theta) * cos(phi), sin(theta) * sin(phi), cos(theta));
            float3 sampleVec = tangentSample.x * right + tangentSample.y * up + tangentSample.z * N;
            irradiance += gEnvMap.SampleLevel(gLinearClamp, sampleVec, 0).rgb * cos(theta) * sin(theta);
            nrSamples += 1.0;
        }
    }
    irradiance = PI * irradiance / max(nrSamples, 1.0);
    gOutCube[dtid] = float4(irradiance, 1.0);
}

// 3. Prefiltered Env Map 生成 (Mip ごと)
[numthreads(8, 8, 1)]
void CSGeneratePrefilter(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= gSize || dtid.y >= gSize || dtid.z >= 6) return;

    float2 uv = (float2(dtid.xy) + 0.5) / float(gSize) * 2.0 - 1.0;
    float3 N  = CubeUVToDir(dtid.z, uv);
    float3 V  = N;

    static const uint SAMPLE_COUNT = 256u;
    float3 prefilteredColor = float3(0.0, 0.0, 0.0);
    float  totalWeight = 0.0;

    for (uint i = 0u; i < SAMPLE_COUNT; ++i) {
        float2 Xi = Hammersley(i, SAMPLE_COUNT);
        float3 H  = ImportanceSampleGGX(Xi, N, gRoughness);
        float3 L  = normalize(2.0 * dot(V, H) * H - V);

        float NdotL = max(dot(N, L), 0.0);
        if (NdotL > 0.0) {
            prefilteredColor += gEnvMap.SampleLevel(gLinearClamp, L, 0).rgb * NdotL;
            totalWeight      += NdotL;
        }
    }

    prefilteredColor /= max(totalWeight, 1e-4);
    gOutCube[dtid] = float4(prefilteredColor, 1.0);
}

// 4. Split-Sum BRDF LUT 生成
[numthreads(8, 8, 1)]
void CSGenerateBrdfLUT(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= gSize || dtid.y >= gSize) return;

    float NdotV     = max((float(dtid.x) + 0.5) / float(gSize), 1e-4);
    float roughness = max((float(dtid.y) + 0.5) / float(gSize), 1e-4);

    float3 V = float3(sqrt(max(1.0 - NdotV * NdotV, 0.0)), 0.0, NdotV);
    float3 N = float3(0.0, 0.0, 1.0);

    float A = 0.0;
    float B = 0.0;
    static const uint SAMPLE_COUNT = 256u;

    for (uint i = 0u; i < SAMPLE_COUNT; ++i) {
        float2 Xi = Hammersley(i, SAMPLE_COUNT);
        float3 H  = ImportanceSampleGGX(Xi, N, roughness);
        float3 L  = normalize(2.0 * dot(V, H) * H - V);

        float NdotL = max(L.z, 0.0);
        float NdotH = max(H.z, 0.0);
        float VdotH = max(dot(V, H), 0.0);

        if (NdotL > 0.0) {
            float G     = GeometrySmith_IBL(N, V, L, roughness);
            float G_Vis = (G * VdotH) / max(NdotH * NdotV, 1e-5);
            float Fc    = pow(1.0 - VdotH, 5.0);

            A += (1.0 - Fc) * G_Vis;
            B += Fc * G_Vis;
        }
    }

    gOutLut[dtid.xy] = float2(A, B) / float(SAMPLE_COUNT);
}
