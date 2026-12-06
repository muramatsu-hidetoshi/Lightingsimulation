cbuffer SMAACB : register(b0) {
    float2 gTexelSize;
    float  gThreshold;
    int    gMaxSearchSteps;
    int    gDebugView;
    float3 gPad;
};

Texture2D<float4> gColorTex   : register(t0);
Texture2D<float2> gEdgesTex   : register(t1);
Texture2D<float4> gWeightsTex : register(t2);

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

float Luma(float3 c) {
    return dot(c, float3(0.2126, 0.7152, 0.0722));
}

// Pass 1: ルミナンス＋ローカルコントラスト適応エッジ検出
float2 PSEdgeDetection(VSOutput input) : SV_Target0 {
    float2 uv = input.uv;
    float  lC = Luma(gColorTex.SampleLevel(gPointClamp, uv, 0).rgb);
    float  lL = Luma(gColorTex.SampleLevel(gPointClamp, uv + float2(-gTexelSize.x, 0.0), 0).rgb);
    float  lT = Luma(gColorTex.SampleLevel(gPointClamp, uv + float2(0.0, -gTexelSize.y), 0).rgb);

    float2 delta = float2(abs(lC - lL), abs(lC - lT));
    float2 edges = step(gThreshold, delta);
    if (dot(edges, float2(1.0, 1.0)) == 0.0) {
        return float2(0.0, 0.0);
    }

    float lR  = Luma(gColorTex.SampleLevel(gPointClamp, uv + float2( gTexelSize.x, 0.0), 0).rgb);
    float lB  = Luma(gColorTex.SampleLevel(gPointClamp, uv + float2(0.0,  gTexelSize.y), 0).rgb);
    float lLL = Luma(gColorTex.SampleLevel(gPointClamp, uv + float2(-2.0 * gTexelSize.x, 0.0), 0).rgb);
    float lTT = Luma(gColorTex.SampleLevel(gPointClamp, uv + float2(0.0, -2.0 * gTexelSize.y), 0).rgb);

    float maxDelta = max(max(delta.x, delta.y), max(abs(lC - lR), abs(lC - lB)));
    maxDelta = max(maxDelta, max(abs(lL - lLL), abs(lT - lTT)));

    // ローカルコントラスト適応: 周辺最大差の 1/2 未満の弱いエッジを抑制
    edges *= step(maxDelta * 0.5, delta);
    return edges; // r: 垂直エッジ(左境界), g: 水平エッジ(上境界)
}

// 水平エッジの左右探索距離と交差端の垂直エッジを取得
float SearchXLeft(float2 uv, int maxSteps) {
    float2 p = uv;
    int i = 0;
    [loop]
    for (; i < maxSteps; ++i) {
        p.x -= gTexelSize.x;
        float2 e = gEdgesTex.SampleLevel(gPointClamp, p, 0);
        if (e.g < 0.5) {
            break;
        }
    }
    return float(i);
}

float SearchXRight(float2 uv, int maxSteps) {
    float2 p = uv;
    int i = 0;
    [loop]
    for (; i < maxSteps; ++i) {
        p.x += gTexelSize.x;
        float2 e = gEdgesTex.SampleLevel(gPointClamp, p, 0);
        if (e.g < 0.5) {
            break;
        }
    }
    return float(i);
}

float SearchYUp(float2 uv, int maxSteps) {
    float2 p = uv;
    int i = 0;
    [loop]
    for (; i < maxSteps; ++i) {
        p.y -= gTexelSize.y;
        float2 e = gEdgesTex.SampleLevel(gPointClamp, p, 0);
        if (e.r < 0.5) {
            break;
        }
    }
    return float(i);
}

float SearchYDown(float2 uv, int maxSteps) {
    float2 p = uv;
    int i = 0;
    [loop]
    for (; i < maxSteps; ++i) {
        p.y += gTexelSize.y;
        float2 e = gEdgesTex.SampleLevel(gPointClamp, p, 0);
        if (e.r < 0.5) {
            break;
        }
    }
    return float(i);
}

// 階段パターンのサブピクセル・カバー面積（解析計算）
float2 ComputeStepArea(float d1, float d2, float c1Up, float c1Down, float c2Up, float c2Down) {
    float len = d1 + d2 + 1.0;
    if (len <= 1.0) {
        return float2(0.0, 0.0);
    }

    // 中央からの正規化位置 (-0.5 .. +0.5)
    float pos = (d1 + 0.5) / len;
    float wTop    = 0.0;
    float wBottom = 0.0;

    // 左/上端のコーナーに応じた三角形面積
    if (c1Up > 0.5 && c1Down < 0.5) {
        // 上側に折れるコーナー: 左半分で上ピクセルを混ぜる
        wTop += max(0.0, 0.5 - pos);
    } else if (c1Down > 0.5 && c1Up < 0.5) {
        // 下側に折れるコーナー: 左半分で下ピクセルを混ぜる
        wBottom += max(0.0, 0.5 - pos);
    }

    // 右/下端のコーナーに応じた三角形面積
    if (c2Up > 0.5 && c2Down < 0.5) {
        wTop += max(0.0, pos - 0.5);
    } else if (c2Down > 0.5 && c2Up < 0.5) {
        wBottom += max(0.0, pos - 0.5);
    }

    return saturate(float2(wTop, wBottom));
}

// Pass 2: ブレンド重み計算 (r: 上, g: 下, b: 左, a: 右)
float4 PSBlendingWeight(VSOutput input) : SV_Target0 {
    float2 uv = input.uv;
    float2 e  = gEdgesTex.SampleLevel(gPointClamp, uv, 0);
    float4 weights = float4(0.0, 0.0, 0.0, 0.0);
    int maxSteps = clamp(gMaxSearchSteps, 4, 32);

    // 水平エッジ (e.g) の解析
    if (e.g > 0.5) {
        float dL = SearchXLeft(uv, maxSteps);
        float dR = SearchXRight(uv, maxSteps);

        float2 endL = uv - float2(dL * gTexelSize.x, 0.0);
        float2 endR = uv + float2((dR + 1.0) * gTexelSize.x, 0.0);

        float cL_up   = gEdgesTex.SampleLevel(gPointClamp, endL + float2(0.0, -gTexelSize.y), 0).r;
        float cL_down = gEdgesTex.SampleLevel(gPointClamp, endL, 0).r;
        float cR_up   = gEdgesTex.SampleLevel(gPointClamp, endR + float2(0.0, -gTexelSize.y), 0).r;
        float cR_down = gEdgesTex.SampleLevel(gPointClamp, endR, 0).r;

        weights.rg = ComputeStepArea(dL, dR, cL_up, cL_down, cR_up, cR_down);
    }

    // 垂直エッジ (e.r) の解析
    if (e.r > 0.5) {
        float dU = SearchYUp(uv, maxSteps);
        float dD = SearchYDown(uv, maxSteps);

        float2 endU = uv - float2(0.0, dU * gTexelSize.y);
        float2 endD = uv + float2(0.0, (dD + 1.0) * gTexelSize.y);

        float cU_left  = gEdgesTex.SampleLevel(gPointClamp, endU + float2(-gTexelSize.x, 0.0), 0).g;
        float cU_right = gEdgesTex.SampleLevel(gPointClamp, endU, 0).g;
        float cD_left  = gEdgesTex.SampleLevel(gPointClamp, endD + float2(-gTexelSize.x, 0.0), 0).g;
        float cD_right = gEdgesTex.SampleLevel(gPointClamp, endD, 0).g;

        weights.ba = ComputeStepArea(dU, dD, cU_left, cU_right, cD_left, cD_right);
    }

    return weights;
}

// Pass 3: 近傍ブレンド（バイリニア補間を用いた高速サブピクセル合成）
float4 PSNeighborhoodBlending(VSOutput input) : SV_Target0 {
    float2 uv = input.uv;

    if (gDebugView == 1) {
        float2 e = gEdgesTex.SampleLevel(gPointClamp, uv, 0);
        return float4(e.r, e.g, 0.0, 1.0);
    }
    if (gDebugView == 2) {
        return float4(gWeightsTex.SampleLevel(gPointClamp, uv, 0).rgb, 1.0);
    }

    float4 wC = gWeightsTex.SampleLevel(gPointClamp, uv, 0);
    float  wR = gWeightsTex.SampleLevel(gPointClamp, uv + float2(gTexelSize.x, 0.0), 0).b;
    float  wB = gWeightsTex.SampleLevel(gPointClamp, uv + float2(0.0, gTexelSize.y), 0).r;

    // 水平・垂直の近傍重みをまとめて、最大方向へオフセットサンプリング
    float4 a = float4(wR, wB, wC.g, wC.b); // right, bottom, top-neighbor, left-neighbor
    float2 hv = float2(a.x + a.w, a.y + a.z);

    if (hv.x + hv.y < 1e-4) {
        return gColorTex.SampleLevel(gPointClamp, uv, 0);
    }

    bool horiz = (hv.x > hv.y);
    float2 blendingWeight = horiz ? float2(a.x, a.w) : float2(a.y, a.z);
    float2 dir            = horiz ? float2(1.0, 0.0) : float2(0.0, 1.0);
    float  totalW         = blendingWeight.x + blendingWeight.y;
    blendingWeight       /= max(totalW, 1e-5);

    float4 color = float4(0.0, 0.0, 0.0, 0.0);
    color += blendingWeight.x * gColorTex.SampleLevel(gLinearClamp, uv + dir * (a.x * horiz + a.y * (!horiz)) * gTexelSize, 0);
    color += blendingWeight.y * gColorTex.SampleLevel(gLinearClamp, uv - dir * (a.w * horiz + a.z * (!horiz)) * gTexelSize, 0);
    return float4(color.rgb, 1.0);
}
