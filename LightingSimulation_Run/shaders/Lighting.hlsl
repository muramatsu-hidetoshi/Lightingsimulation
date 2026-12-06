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
    uint   lightingMask; // 0: All, bitmask for LightingID
    float3 right;
    float  sizeX;        // Area: Width, Tube: Length
    float3 up;
    float  sizeY;        // Area: Height, Tube: Radius
    float3 secondaryColor; // Hemisphere: Ground Color
    int    cookieIndex;    // Projector: -1=none, -2..-4=procedural, 0..3=cookie texture
};

struct MaterialInstanceData {
    float3 clayBaseColor;
    float  clayRimPower;

    float3 hologramColor;
    float  hologramScanFreq;

    float3 animeRimColor;
    float  hologramSpeed;

    float3 sssColor;
    float  animeRimPower;

    float  animeRimIntensity;
    float  sssWrap;
    float  sssStrength;
    float  painterlyBands;

    float  painterlyBrushScale;
    float  painterlyJitter;
    float  comicDotScale;
    float  comicHatchScale;

    float3 comicInkColor;
    float  comicDotThreshold;

    float  comicHatchThreshold;
    float  pad0;
    float  pad1;
    float  pad2;
};

cbuffer LightingCB : register(b0) {
    float4x4 gInvViewProj;
    float4x4 gShadowViewProjs[20];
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
    int      gToonIndirectCurveEnabled;
    float    gPad2;
    float3   gToonShadowTint;
    float    gPad3;

    float4x4 gView;
    float    gTime;
    float    gIblRotation;
    float    gNearZ;
    float    gFarZ;
    int      gClusteredEnabled;
    int      gClusterHeatmap;
    int      gSunShadowIndex;
    int      gCsmVisualize;
    float4   gCsmSplits; // xyz: split far, w: cascadeCount

    float4   gLayerScale[8]; // x: directScale, y: iblScale, z: shadowStrength, w: pitchScale
    float4   gLayerTint[8];  // xyz: tintColor
};

Texture2D<float4>                      gAlbedoMetallic  : register(t0);
Texture2D<float4>                      gNormalRoughness : register(t1);
Texture2D<uint4>                       gIds             : register(t2);
Texture2D<float>                       gDepth           : register(t3);
Texture2DArray<float>                  gShadowMap       : register(t4);
Texture2D<float>                       gSsaoMap         : register(t5);
StructuredBuffer<LightData>            gLights          : register(t6);
TextureCube<float4>                    gIrradianceMap   : register(t7);
TextureCube<float4>                    gPrefilterMap    : register(t8);
Texture2D<float2>                      gBrdfLut         : register(t9);
TextureCube<float4>                    gEnvMap          : register(t10);
StructuredBuffer<MaterialInstanceData> gMaterials       : register(t11);
Texture2D<float4>                      gCookie0         : register(t12);
Texture2D<float4>                      gCookie1         : register(t13);
Texture2D<float4>                      gCookie2         : register(t14);
Texture2D<float4>                      gCookie3         : register(t15);
Texture2D<float2>                      gToonRamp        : register(t16);
StructuredBuffer<uint2>                gClusterGrid     : register(t17);
StructuredBuffer<uint>                 gLightIndexList  : register(t18);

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

float3 EvaluateCookie(int cookieIdx, float2 uv) {
    float3 result = float3(1.0, 1.0, 1.0);
    if (cookieIdx == 0) {
        result = gCookie0.SampleLevel(gLinearClamp, uv, 0).rgb;
    } else if (cookieIdx == 1) {
        result = gCookie1.SampleLevel(gLinearClamp, uv, 0).rgb;
    } else if (cookieIdx == 2) {
        result = gCookie2.SampleLevel(gLinearClamp, uv, 0).rgb;
    } else if (cookieIdx == 3) {
        result = gCookie3.SampleLevel(gLinearClamp, uv, 0).rgb;
    } else if (cookieIdx == -2) {
        // 格子窓
        float2 g = abs(frac(uv * 4.0) - 0.5);
        float frame = step(0.08, g.x) * step(0.08, g.y);
        result = float3(frame, frame, frame);
    } else if (cookieIdx == -3) {
        // ステンドグラス
        float2 cell = floor(uv * 5.0);
        float2 f = abs(frac(uv * 5.0) - 0.5);
        float border = smoothstep(0.40, 0.46, max(f.x, f.y));
        float h = frac(sin(dot(cell, float2(12.9898, 78.233))) * 43758.5453);
        float3 glass = (h < 0.33) ? float3(1.0, 0.25, 0.30) : ((h < 0.66) ? float3(0.25, 0.75, 1.0) : float3(1.0, 0.85, 0.25));
        result = lerp(glass, float3(0.05, 0.05, 0.05), border);
    } else if (cookieIdx == -4) {
        // 円形ゴボ
        float2 c = frac(uv * 5.0) - 0.5;
        float dotMask = 1.0 - smoothstep(0.22, 0.28, length(c));
        result = float3(dotMask, dotMask, dotMask);
    }
    return result;
}

float EvaluateIESProfile(int profileIdx, float theta, float phi) {
    float t = saturate(theta / (PI * 0.55));
    float result = 1.0;
    if (profileIdx >= 0) {
        result = gCookie0.SampleLevel(gLinearClamp, float2(t, 0.5), 0).r;
    } else if (profileIdx == -3) {
        // Batwing 街灯: 斜め 40 度付近にピーク
        float lobe1 = exp(-pow((t - 0.55) * 4.5, 2.0));
        float center = 0.25 * exp(-t * t * 6.0);
        result = saturate((lobe1 + center) * (1.0 - smoothstep(0.85, 1.0, t)));
    } else if (profileIdx == -4) {
        // Starburst / Clover: 6 枚花びら光条
        float petals = 0.6 + 0.4 * cos(phi * 6.0);
        float beam   = exp(-t * t * 3.5) + 0.45 * exp(-pow((t - 0.55) * 6.0, 2.0));
        result = saturate(beam * petals * (1.0 - smoothstep(0.85, 1.0, t)));
    } else {
        // -2 (デフォルト): Three-Lobe Downlight (中心ビーム + 二重輪)
        float core  = exp(-t * t * 14.0);
        float ring1 = 0.55 * exp(-pow((t - 0.42) * 9.0, 2.0));
        float ring2 = 0.35 * exp(-pow((t - 0.72) * 10.0, 2.0));
        result = saturate((core + ring1 + ring2) * (1.0 - smoothstep(0.88, 1.0, t)));
    }
    return result;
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

int SelectSunCascade(float3 worldPos) {
    float viewZ = mul(gView, float4(worldPos, 1.0)).z;
    if (viewZ < gCsmSplits.x) return 0;
    if (viewZ < gCsmSplits.y) return 1;
    return 2;
}

float ComputeShadowFactor(float3 worldPos, float3 N, int shadowIndex, uint lightType, float3 lightPos) {
    if (gShadowEnabled == 0 || shadowIndex < 0 || shadowIndex >= 20) {
        return 1.0;
    }

    float3 biasedPos = worldPos + N * gShadowNormalBias;
    int    sliceIdx  = shadowIndex;
    if (lightType == 1u || lightType == 8u) {
        sliceIdx += SelectPointShadowFace(biasedPos - lightPos);
    } else if (lightType == 0u && shadowIndex == gSunShadowIndex && gCsmSplits.w > 1.5) {
        sliceIdx += SelectSunCascade(worldPos);
    }
    if (sliceIdx < 0 || sliceIdx >= 20) {
        return 1.0;
    }

    float4 shadowClip = mul(gShadowViewProjs[sliceIdx], float4(biasedPos, 1.0));
    if (shadowClip.w <= 1e-5) {
        return 1.0;
    }
    float3 shadowNdc  = shadowClip.xyz / shadowClip.w;
    float2 shadowUv   = shadowNdc.xy * float2(0.5, -0.5) + 0.5;

    if (shadowUv.x < 0.0 || shadowUv.x > 1.0 || shadowUv.y < 0.0 || shadowUv.y > 1.0 ||
        shadowNdc.z < 0.0 || shadowNdc.z > 1.0) {
        return 1.0;
    }

    float compareDepth = shadowNdc.z - gShadowBias;
    float slice        = float(sliceIdx);
    if (gShadowPcf == 0) {
        return gShadowMap.SampleCmpLevelZero(gShadowSampler, float3(shadowUv, slice), compareDepth);
    }

    float texelSize = 1.0 / max(gShadowMapSize, 1.0);
    float sum = 0.0;
    [unroll]
    for (int y = -1; y <= 1; ++y) {
        [unroll]
        for (int x = -1; x <= 1; ++x) {
            sum += gShadowMap.SampleCmpLevelZero(gShadowSampler, float3(shadowUv + float2(x, y) * texelSize, slice), compareDepth);
        }
    }
    return sum / 9.0;
}

float3 RotateY(float3 v, float rad) {
    float s, c;
    sincos(rad, s, c);
    return float3(c * v.x + s * v.z, v.y, -s * v.x + c * v.z);
}

float4 PSMain(VSOutput input) : SV_Target0 {
    int3 texCoord = int3(input.position.xy, 0);
    float depth = gDepth.Load(texCoord);

    // 背景（深度 1.0）
    if (depth >= 0.99999) {
        if (gDrawSkybox != 0) {
            float3 farWorld = ReconstructWorldPos(input.uv, 1.0);
            float3 rayDir   = RotateY(normalize(farWorld - gCameraPos), gIblRotation);
            return float4(gEnvMap.SampleLevel(gLinearClamp, rayDir, 0).rgb * gIblIntensity, 1.0);
        }
        return float4(0.015, 0.022, 0.045, 1.0);
    }

    float4 rt0 = gAlbedoMetallic.Load(texCoord);
    float4 rt1 = gNormalRoughness.Load(texCoord);
    uint4  rt2 = gIds.Load(texCoord);

    float3 albedo     = rt0.rgb;
    float  metallic   = saturate(rt0.a);
    float3 N          = normalize(rt1.rgb);
    float  roughness  = clamp(rt1.a, 0.04, 1.0);
    uint   materialId = rt2.r;
    uint   lightingId = rt2.g;
    uint   matIdx     = min(rt2.a, 255u);
    uint   layerIdx   = min(lightingId, 7u);
    MaterialInstanceData matData = gMaterials[matIdx];
    float4 layerScale = gLayerScale[layerIdx];
    float3 layerTint  = gLayerTint[layerIdx].rgb;

    float3 worldPos = ReconstructWorldPos(input.uv, depth);
    float3 V = normalize(gCameraPos - worldPos);
    float  NdotV = max(dot(N, V), 1e-4);

    // 0: Unlit (ライト無視・そのまま出力)
    if (materialId == 0u) {
        return float4(albedo, 1.0);
    }

    // 3: MatCap / Clay (ビュー空間法線による擬似スタジオ粘土シェーディング)
    if (materialId == 3u) {
        float3 Nv       = normalize(mul((float3x3)gView, N));
        float3 keyDir   = normalize(float3(-0.45, 0.65, -0.60));
        float3 fillDir  = normalize(float3(0.55, -0.25, -0.50));
        float  keyDiff  = saturate(dot(Nv, keyDir) * 0.5 + 0.5);
        float  fillDiff = saturate(dot(Nv, fillDir)) * 0.25;
        float3 H_mc     = normalize(keyDir + float3(0.0, 0.0, -1.0));
        float  spec     = pow(saturate(dot(Nv, H_mc)), lerp(8.0, 48.0, 1.0 - roughness)) * 0.25;
        float  rim      = pow(saturate(1.0 - abs(Nv.z)), matData.clayRimPower) * 0.35;
        float3 clayCol  = matData.clayBaseColor * lerp(float3(0.35, 0.30, 0.32), float3(1.15, 1.12, 1.08), keyDiff)
                        + matData.clayBaseColor * fillDiff + float3(spec, spec, spec) + matData.clayBaseColor * rim;
        return float4(clayCol * max(albedo, float3(0.25, 0.25, 0.25)), 1.0);
    }

    // 4: Hologram (フレネル輪郭発光＋ワールド Y 走査線)
    if (materialId == 4u) {
        float fresnel  = pow(saturate(1.0 - NdotV), 2.2);
        float scanline = 0.5 + 0.5 * sin(worldPos.y * matData.hologramScanFreq - gTime * matData.hologramSpeed);
        scanline       = smoothstep(0.25, 0.95, scanline);
        float flicker  = 0.88 + 0.12 * sin(gTime * 17.0);
        float3 holo    = matData.hologramColor * (0.35 + fresnel * 2.4 + scanline * 0.85) * flicker;
        return float4(holo * max(albedo, float3(0.2, 0.2, 0.2)), 1.0);
    }

    float3 F0 = lerp(float3(0.04, 0.04, 0.04), albedo, metallic);

    const bool isToonMat     = (materialId == 2u || materialId == 5u || materialId == 9u);
    const bool isRimAnime    = (materialId == 5u);
    const bool isSss         = (materialId == 7u);
    const bool isPainterly   = (materialId == 8u);
    const bool isComic       = (materialId == 9u);
    const float effToonBlend = isToonMat ? 1.0 : gToonBlend;

    // 8: Painterly 用の筆致ハッシュと法線ゆらぎ
    float brushNoise = 0.0;
    if (isPainterly) {
        float2 cell = floor(input.position.xy / max(matData.painterlyBrushScale, 2.0));
        brushNoise = frac(sin(dot(cell, float2(12.9898, 78.233))) * 43758.5453) - 0.5;
        N = normalize(N + float3(brushNoise, -brushNoise, brushNoise * 0.5) * matData.painterlyJitter);
        NdotV = max(dot(N, V), 1e-4);
    }

    float3 R = reflect(-V, N);
    float3 directTotal = float3(0.0, 0.0, 0.0);

    uint clusterOffset = 0u;
    uint loopCount     = gLightCount;
    if (gClusteredEnabled != 0) {
        float viewZ = clamp(mul(gView, float4(worldPos, 1.0)).z, gNearZ, gFarZ);
        uint  cx    = min((uint)(input.uv.x * 16.0), 15u);
        uint  cy    = min((uint)(input.uv.y * 9.0), 8u);
        uint  cz    = min((uint)(log(viewZ / gNearZ) / log(gFarZ / gNearZ) * 24.0), 23u);
        uint  cIdx  = (cz * 9u + cy) * 16u + cx;
        uint2 grid  = gClusterGrid[cIdx];
        clusterOffset = grid.x;
        loopCount     = grid.y;
    }

    for (uint k = 0; k < loopCount; ++k) {
        uint      i     = (gClusteredEnabled != 0) ? gLightIndexList[clusterOffset + k] : k;
        LightData light = gLights[i];
        if (light.intensity <= 0.0) {
            continue;
        }
        if (light.lightingMask != 0 && (light.lightingMask & (1u << lightingId)) == 0) {
            continue;
        }

        // 5: Hemisphere Light (空色・地面色の2色環境補助光)
        if (light.type == 5u) {
            float3 hemiCol = lerp(light.secondaryColor, light.color, N.y * 0.5 + 0.5);
            directTotal += (albedo / PI) * hemiCol * light.intensity;
            continue;
        }

        float3 L             = float3(0.0, 1.0, 0.0);
        float3 L_spec        = L;
        float  attenuation   = 1.0;
        float  specRoughness = roughness;
        float3 cookieTint    = float3(1.0, 1.0, 1.0);
        float3 diffCookie    = float3(1.0, 1.0, 1.0);

        if (light.type == 0u) {
            L      = normalize(-light.direction);
            L_spec = L;
        } else if (light.type == 3u) {
            // 3: AreaRect (代表点法)
            float3 lDir  = normalize(light.direction);
            float3 lRight = normalize(light.right);
            float3 lUp    = normalize(light.up);

            float3 toCenter = light.position - worldPos;
            if (dot(-toCenter, lDir) <= 0.0) {
                continue; // 面光源の裏側
            }

            float halfW = max(light.sizeX * 0.5, 0.05);
            float halfH = max(light.sizeY * 0.5, 0.05);

            // Diffuse 用: 面上の最近接点
            float projR = clamp(dot(-toCenter, lRight), -halfW, halfW);
            float projU = clamp(dot(-toCenter, lUp),    -halfH, halfH);
            float3 closestPt = light.position + lRight * projR + lUp * projU;
            float3 toClosest = closestPt - worldPos;
            float  distSq    = dot(toClosest, toClosest);
            float  dist      = sqrt(max(distSq, 1e-6));
            L = toClosest / dist;

            float ratio  = saturate(dist / max(light.range, 0.01));
            float window = pow(saturate(1.0 - pow(ratio, 4.0)), 2.0);
            attenuation = (window / (distSq + 1.0)) * saturate(dot(-L, lDir) * 1.5);

            // Specular 用: 反射ベクトル R と面光源平面の交点を矩形内にクランプ
            float denom = dot(R, lDir);
            float3 specPt = closestPt;
            if (abs(denom) > 1e-4) {
                float tPlane = dot(light.position - worldPos, lDir) / denom;
                if (tPlane > 0.0) {
                    float3 hitPt = worldPos + R * tPlane;
                    float3 dHit  = hitPt - light.position;
                    float  sr    = clamp(dot(dHit, lRight), -halfW, halfW);
                    float  su    = clamp(dot(dHit, lUp),    -halfH, halfH);
                    specPt = light.position + lRight * sr + lUp * su;
                }
            }
            L_spec = normalize(specPt - worldPos);
            float areaSize = max(light.sizeX, light.sizeY);
            specRoughness = saturate(roughness + areaSize * 0.18 / max(dist, 0.4));

            if (light.cookieIndex != -1) {
                float3 dSpec = specPt - light.position;
                float2 specUv = float2(dot(dSpec, lRight) / (2.0 * halfW) + 0.5, 0.5 - dot(dSpec, lUp) / (2.0 * halfH));
                float2 diffUv = float2(projR / (2.0 * halfW) + 0.5, 0.5 - projU / (2.0 * halfH));
                cookieTint = EvaluateCookie(light.cookieIndex, saturate(specUv));
                diffCookie = lerp(EvaluateCookie(light.cookieIndex, saturate(diffUv)),
                                  EvaluateCookie(light.cookieIndex, float2(0.5, 0.5)), 0.45);
            }
        } else if (light.type == 7u) {
            // 7: AreaDisk (円盤面光源・代表点法)
            float3 lDir   = normalize(light.direction);
            float3 lRight = normalize(light.right);
            float3 lUp    = normalize(light.up);
            float3 toCenter = light.position - worldPos;
            if (dot(-toCenter, lDir) <= 0.0) {
                continue;
            }
            float rad = max(light.sizeX, 0.05);
            float2 pProj = float2(dot(-toCenter, lRight), dot(-toCenter, lUp));
            float  pLen  = length(pProj);
            float2 pClamp = pProj * min(1.0, rad / max(pLen, 1e-5));
            float3 closestPt = light.position + lRight * pClamp.x + lUp * pClamp.y;
            float3 toClosest = closestPt - worldPos;
            float  distSq    = dot(toClosest, toClosest);
            float  dist      = sqrt(max(distSq, 1e-6));
            L = toClosest / dist;

            float ratio  = saturate(dist / max(light.range, 0.01));
            float window = pow(saturate(1.0 - pow(ratio, 4.0)), 2.0);
            attenuation = (window / (distSq + 1.0)) * saturate(dot(-L, lDir) * 1.5);

            float  denom  = dot(R, lDir);
            float3 specPt = closestPt;
            float2 sp2d   = pClamp;
            if (abs(denom) > 1e-4) {
                float tPlane = dot(light.position - worldPos, lDir) / denom;
                if (tPlane > 0.0) {
                    float3 dHit = (worldPos + R * tPlane) - light.position;
                    float2 h2d  = float2(dot(dHit, lRight), dot(dHit, lUp));
                    float  hLen = length(h2d);
                    sp2d = h2d * min(1.0, rad / max(hLen, 1e-5));
                    specPt = light.position + lRight * sp2d.x + lUp * sp2d.y;
                }
            }
            L_spec = normalize(specPt - worldPos);
            specRoughness = saturate(roughness + rad * 0.22 / max(dist, 0.35));

            if (light.cookieIndex != -1) {
                float2 specUv = sp2d / (2.0 * rad) + 0.5;
                float2 diffUv = pClamp / (2.0 * rad) + 0.5;
                cookieTint = EvaluateCookie(light.cookieIndex, saturate(specUv));
                diffCookie = lerp(EvaluateCookie(light.cookieIndex, saturate(diffUv)),
                                  EvaluateCookie(light.cookieIndex, float2(0.5, 0.5)), 0.45);
            }
        } else if (light.type == 8u) {
            // 8: AreaSphere (球面光源・代表点法)
            float  rad      = max(light.sizeX, 0.05);
            float3 toLight  = light.position - worldPos;
            float  distSq   = dot(toLight, toLight);
            float  dist     = sqrt(max(distSq, 1e-6));
            float  effDist  = max(dist - rad * 0.5, 0.05);
            L = toLight / dist;

            float ratio  = saturate(dist / max(light.range, 0.01));
            float window = pow(saturate(1.0 - pow(ratio, 4.0)), 2.0);
            attenuation  = window / (effDist * effDist + 1.0);

            float3 centerToRay = dot(toLight, R) * R - toLight;
            float  cLen        = length(centerToRay);
            float3 closestPt   = light.position + centerToRay * min(1.0, rad / max(cLen, 1e-5));
            L_spec        = normalize(closestPt - worldPos);
            specRoughness = saturate(roughness + rad * 0.35 / max(dist, 0.3));
        } else if (light.type == 9u) {
            // 9: AreaRing (リングライト / 天使の輪・ドーナツクランプ)
            float3 lDir   = normalize(light.direction);
            float3 lRight = normalize(light.right);
            float3 lUp    = normalize(light.up);
            float3 toCenter = light.position - worldPos;
            if (dot(-toCenter, lDir) <= 0.0) {
                continue;
            }
            float outerR = max(light.sizeX, 0.10);
            float innerR = clamp(light.sizeY, 0.02, outerR - 0.02);

            float2 pProj = float2(dot(-toCenter, lRight), dot(-toCenter, lUp));
            float  pLen  = length(pProj);
            float2 pDir  = (pLen > 1e-5) ? (pProj / pLen) : float2(1.0, 0.0);
            float2 pClamp = pDir * clamp(pLen, innerR, outerR);
            float3 closestPt = light.position + lRight * pClamp.x + lUp * pClamp.y;
            float3 toClosest = closestPt - worldPos;
            float  distSq    = dot(toClosest, toClosest);
            float  dist      = sqrt(max(distSq, 1e-6));
            L = toClosest / dist;

            float ratio  = saturate(dist / max(light.range, 0.01));
            float window = pow(saturate(1.0 - pow(ratio, 4.0)), 2.0);
            attenuation  = (window / (distSq + 1.0)) * saturate(dot(-L, lDir) * 1.5);

            float  denom  = dot(R, lDir);
            float3 specPt = closestPt;
            if (abs(denom) > 1e-4) {
                float tPlane = dot(light.position - worldPos, lDir) / denom;
                if (tPlane > 0.0) {
                    float3 dHit = (worldPos + R * tPlane) - light.position;
                    float2 h2d  = float2(dot(dHit, lRight), dot(dHit, lUp));
                    float  hLen = length(h2d);
                    float2 hDir = (hLen > 1e-5) ? (h2d / hLen) : float2(1.0, 0.0);
                    float2 sp2d = hDir * clamp(hLen, innerR, outerR);
                    specPt = light.position + lRight * sp2d.x + lUp * sp2d.y;
                }
            }
            L_spec = normalize(specPt - worldPos);
            specRoughness = saturate(roughness + (outerR - innerR) * 0.15 / max(dist, 0.35));
        } else if (light.type == 10u) {
            // 10: IES Light (実在照明プロファイル配光)
            float3 toLight = light.position - worldPos;
            float  distSq  = dot(toLight, toLight);
            float  dist    = sqrt(max(distSq, 1e-6));
            L      = toLight / dist;
            L_spec = L;

            float ratio  = saturate(dist / max(light.range, 0.01));
            float window = pow(saturate(1.0 - pow(ratio, 4.0)), 2.0);
            float3 lDir  = normalize(light.direction);
            float  cosA  = clamp(dot(-L, lDir), -1.0, 1.0);
            float  theta = acos(cosA);
            float  phi   = atan2(dot(-L, normalize(light.up)), dot(-L, normalize(light.right)));
            attenuation  = (window / (distSq + 1.0)) * EvaluateIESProfile(light.cookieIndex, theta, phi);
        } else if (light.type == 4u) {
            // 4: Tube Light (線光源・代表点法)
            float3 axis  = normalize(light.right);
            float  halfL = max(light.sizeX * 0.5, 0.05);
            float  rad   = max(light.sizeY, 0.02);
            float3 p0    = light.position - axis * halfL;
            float3 p1    = light.position + axis * halfL;
            float3 Ld    = p1 - p0;
            float3 L0    = p0 - worldPos;

            // Diffuse 用: 線分最近接点
            float tDiff = saturate(dot(-L0, Ld) / max(dot(Ld, Ld), 1e-5));
            float3 ptDiff = p0 + Ld * tDiff;
            float3 toDiff = ptDiff - worldPos;
            float  distSq = dot(toDiff, toDiff);
            float  dist   = sqrt(max(distSq, 1e-6));
            L = toDiff / dist;

            float ratio  = saturate(dist / max(light.range, 0.01));
            float window = pow(saturate(1.0 - pow(ratio, 4.0)), 2.0);
            attenuation = window / (distSq + 1.0);

            // Specular 用: 反射レイ R と線分の最近接点 (Karis 式)
            float rDotLd = dot(R, Ld);
            float ldLenSq = dot(Ld, Ld);
            float tSpec = saturate((rDotLd * dot(R, L0) - dot(L0, Ld)) / max(ldLenSq - rDotLd * rDotLd, 1e-5));
            float3 ptSpec = p0 + Ld * tSpec;
            float3 toSpec = ptSpec - worldPos;
            float  dSpec  = max(length(toSpec), 1e-4);
            L_spec = toSpec / dSpec;
            specRoughness = saturate(roughness + rad * 0.5 / max(dSpec, 0.25));
        } else {
            // 1: Point, 2: Spot, 6: Projector
            float3 toLight = light.position - worldPos;
            float  distSq  = dot(toLight, toLight);
            float  dist    = sqrt(max(distSq, 1e-6));
            L      = toLight / dist;
            L_spec = L;

            float ratio  = saturate(dist / max(light.range, 0.01));
            float window = pow(saturate(1.0 - pow(ratio, 4.0)), 2.0);
            attenuation = window / (distSq + 1.0);

            if (light.type == 2u || light.type == 6u) {
                float3 lDir     = normalize(light.direction);
                float  cosAngle = dot(-L, lDir);
                float  spotAtten = smoothstep(light.outerCos, light.innerCos, cosAngle);
                attenuation *= spotAtten;

                if (light.type == 6u && spotAtten > 0.0) {
                    float3 toPixel = worldPos - light.position;
                    float  lz = dot(toPixel, lDir);
                    if (lz > 0.05) {
                        float tanOuter = sqrt(max(1.0 - light.outerCos * light.outerCos, 1e-4)) / max(light.outerCos, 0.05);
                        float lx = dot(toPixel, normalize(light.right));
                        float ly = dot(toPixel, normalize(light.up));
                        float2 projUv = float2(lx, -ly) / (lz * tanOuter) * 0.5 + 0.5;
                        if (projUv.x >= 0.0 && projUv.x <= 1.0 && projUv.y >= 0.0 && projUv.y <= 1.0) {
                            cookieTint = EvaluateCookie(light.cookieIndex, projUv);
                        } else {
                            attenuation = 0.0;
                        }
                    } else {
                        attenuation = 0.0;
                    }
                }
            }
        }

        if (attenuation <= 0.0) {
            continue;
        }

        // 2.5D: レイヤーごとのライト仰角を寝かせる補正
        if (effToonBlend > 0.0) {
            L.y *= lerp(1.0, layerScale.w, effToonBlend);
            L = normalize(L);
        }

        float rawNdotL = dot(N, L);
        float NdotL = max(rawNdotL, 0.0);
        if (NdotL <= 0.0 && effToonBlend <= 0.0 && !isSss) {
            continue;
        }

        float3 H     = normalize(V + L_spec);
        float  NdotH = max(dot(N, H), 0.0);
        float  HdotV = max(dot(H, V), 0.0);

        float  D = DistributionGGX(NdotH, specRoughness);
        float  G = GeometrySmith(NdotV, max(NdotL, 1e-4), specRoughness);
        float3 F = FresnelSchlick(HdotV, F0);

        float3 specular = (NdotL > 0.0) ? ((D * G * F) / max(4.0 * NdotV * NdotL, 1e-4)) : float3(0.0, 0.0, 0.0);
        float3 kD       = (1.0 - F) * (1.0 - metallic);
        float3 diffuse  = kD * albedo / PI;

        float rawShadow = (light.shadowIndex >= 0) ? ComputeShadowFactor(worldPos, N, light.shadowIndex, light.type, light.position) : 1.0;
        float shadow    = lerp(1.0, rawShadow, layerScale.z);

        // 2.5D / RimAnime: Diffuse のみ階調化カーブ＋影色ティントを適用
        float  directInput = saturate(NdotL * lerp(1.0, shadow, 0.85));
        float  toonStep    = gToonRamp.SampleLevel(gLinearClamp, float2(directInput, 0.5), 0).r;
        float3 toonLit     = lerp(gToonShadowTint * gToonShadowFloor, float3(1.0, 1.0, 1.0), toonStep);
        float3 diffWeight  = lerp(float3(NdotL * shadow, NdotL * shadow, NdotL * shadow), toonLit, effToonBlend);

        // 7: Subsurface Scattering (Wrap Lighting + Back-lit 透過光)
        float3 sssContrib = float3(0.0, 0.0, 0.0);
        if (isSss) {
            float wrapNdotL = saturate((rawNdotL + matData.sssWrap) / (1.0 + matData.sssWrap));
            float scatter   = smoothstep(0.0, matData.sssWrap, wrapNdotL) * (1.0 - NdotL);
            float backLit   = pow(saturate(dot(V, -L)), 3.0) * 0.65;
            sssContrib      = matData.sssColor * albedo * (scatter + backLit) * matData.sssStrength * lerp(0.35, 1.0, shadow);
        }

        // 8: Painterly 量子化
        if (isPainterly) {
            float bands = max(matData.painterlyBands, 2.0);
            float q = floor((NdotL * shadow + brushNoise * 0.15) * bands + 0.5) / bands;
            diffWeight = float3(saturate(q), saturate(q), saturate(q));
        }

        float3 lightRadiance = light.color * light.intensity * attenuation;
        directTotal += ((diffuse * diffWeight + sssContrib) * diffCookie + specular * cookieTint * (NdotL * shadow)) * lightRadiance;
    }

    // Split-Sum IBL
    float3 F_ibl = FresnelSchlickRoughness(NdotV, F0, roughness);
    float3 kD_ibl = (1.0 - F_ibl) * (1.0 - metallic);

    float3 irradiance = gIrradianceMap.SampleLevel(gLinearClamp, RotateY(N, gIblRotation), 0).rgb;
    float3 diffuseIBL = kD_ibl * irradiance * albedo;

    // 2.5D: 間接光 Diffuse の階調化カーブ＋彩度調整＋SSAO 影色マスク
    float ao = (gSsaoEnabled != 0) ? gSsaoMap.Load(texCoord) : 1.0;
    if (effToonBlend > 0.0) {
        float3 satDiffuse = AdjustSaturation(diffuseIBL, gToonIndirectSat);
        if (gToonIndirectCurveEnabled != 0) {
            float irrLum = dot(irradiance * ao, float3(0.2126, 0.7152, 0.0722));
            float rampY  = gToonRamp.SampleLevel(gLinearClamp, float2(saturate(irrLum), 0.5), 0).g;
            float scale  = rampY / max(irrLum, 1e-4);
            satDiffuse  *= lerp(1.0, min(scale, 3.0), effToonBlend);
        }
        float3 aoTinted   = lerp(satDiffuse * gToonShadowTint, satDiffuse, ao);
        diffuseIBL = lerp(diffuseIBL * ao, aoTinted, effToonBlend);
    } else {
        diffuseIBL *= ao;
    }

    float3 prefiltered = gPrefilterMap.SampleLevel(gLinearClamp, RotateY(R, gIblRotation), roughness * gMaxPrefilterLod).rgb;
    float2 brdf = gBrdfLut.SampleLevel(gLinearClamp, float2(NdotV, roughness), 0).rg;
    float3 specularIBL = prefiltered * (F_ibl * brdf.x + brdf.y) * ao;

    float3 ambient = (diffuseIBL + specularIBL) * gIblIntensity;

    // 5: Rim Light / Anime 用の強リム加算
    float3 extraEmissive = float3(0.0, 0.0, 0.0);
    if (isRimAnime) {
        float rim = smoothstep(0.45, 0.75, pow(saturate(1.0 - NdotV), matData.animeRimPower));
        extraEmissive += matData.animeRimColor * rim * matData.animeRimIntensity;
    }

    float3 finalColor = (directTotal * layerScale.x + ambient * layerScale.y) * layerTint + extraEmissive;

    // 8: Painterly の最終色ポスタリゼーション
    if (isPainterly) {
        float bands = max(matData.painterlyBands, 2.0);
        float luma  = max(dot(finalColor, float3(0.2126, 0.7152, 0.0722)), 1e-4);
        float qLuma = floor((luma + brushNoise * 0.08) * bands + 0.5) / bands;
        finalColor *= (qLuma / luma);
    }

    // 9: Comic (アメコミ風ハーフトーン点＋クロスハッチング線)
    if (isComic) {
        float luma = dot(finalColor, float3(0.2126, 0.7152, 0.0722));
        // 輝度を 0..1 付近へ圧縮して階調判定に使う
        float tone = saturate(luma / (luma + 0.65));

        // 回転グリッドによる Ben-Day ハーフトーンドット（中間暗部〜影）
        float2 p = input.position.xy;
        float2 rotP = float2(p.x * 0.8660254 - p.y * 0.5, p.x * 0.5 + p.y * 0.8660254);
        float  dotCell = max(matData.comicDotScale, 3.0);
        float2 cellUv  = frac(rotP / dotCell) - 0.5;
        float  dotDist = length(cellUv);
        float  dotDarkness = saturate((matData.comicDotThreshold - tone) / max(matData.comicDotThreshold, 0.05));
        float  dotRadius   = dotDarkness * 0.48;
        float  dotMask     = (tone < matData.comicDotThreshold) ? (1.0 - smoothstep(dotRadius - 0.06, dotRadius + 0.06, dotDist)) : 0.0;

        // 斜線クロスハッチング（深い影部）
        float hatchStep = max(matData.comicHatchScale, 2.0);
        float line1 = abs(frac((p.x + p.y) / hatchStep) - 0.5);
        float line2 = abs(frac((p.x - p.y) / hatchStep) - 0.5);
        float hatchMask = 0.0;
        if (tone < matData.comicHatchThreshold) {
            hatchMask = max(hatchMask, 1.0 - smoothstep(0.10, 0.18, line1));
        }
        if (tone < matData.comicHatchThreshold * 0.55) {
            hatchMask = max(hatchMask, 1.0 - smoothstep(0.10, 0.18, line2));
        }

        // パキッとしたアニメ/コミック色のベースに点と線のインクを合成
        float inkFactor = saturate(max(dotMask * 0.85, hatchMask));
        finalColor = lerp(finalColor, matData.comicInkColor, inkFactor);
    }

    if (gClusteredEnabled != 0 && gClusterHeatmap != 0) {
        float t = saturate(float(loopCount) / 16.0);
        float3 heatColor = (t < 0.25)
            ? lerp(float3(0.05, 0.08, 0.35), float3(0.0, 0.75, 1.0), t / 0.25)
            : ((t < 0.5)
                ? lerp(float3(0.0, 0.75, 1.0), float3(0.15, 0.95, 0.25), (t - 0.25) / 0.25)
                : ((t < 0.75)
                    ? lerp(float3(0.15, 0.95, 0.25), float3(1.0, 0.85, 0.0), (t - 0.5) / 0.25)
                    : lerp(float3(1.0, 0.85, 0.0), float3(1.0, 0.1, 0.05), (t - 0.75) / 0.25)));
        if (loopCount == 0u) {
            heatColor = float3(0.02, 0.02, 0.08);
        }
        finalColor = lerp(finalColor, heatColor, 0.55);
    }

    if (gCsmVisualize != 0 && gSunShadowIndex >= 0 && gCsmSplits.w > 1.5) {
        int cas = SelectSunCascade(worldPos);
        float3 casCol = (cas == 0) ? float3(0.2, 0.9, 0.3)
                      : ((cas == 1) ? float3(0.95, 0.85, 0.2) : float3(0.95, 0.25, 0.2));
        finalColor = lerp(finalColor, casCol, 0.3);
    }

    return float4(finalColor, 1.0);
}
