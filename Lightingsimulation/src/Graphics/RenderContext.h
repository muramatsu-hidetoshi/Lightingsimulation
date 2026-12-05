#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>
#include "RenderTarget.h"
#include "LightData.h"
#include "Material.h"
#include "GpuProfiler.h"

class Mesh;
class Scene;

/// デバッグ用のG-Buffer / 中間バッファ表示モード
enum class DebugViewMode : int {
    Final = 0,
    Albedo,
    Normal,
    Roughness,
    Metallic,
    Depth,
    ShadowMap,
    SSAO,
};

/// トゥーン階調化カーブの制御点 (0..1)。
struct ToonCurvePoint {
    float x = 0.0f;
    float y = 0.0f;
};

/// 直接光・間接光用の階調化カーブ。
struct ToonCurve {
    bool                        stepMode = true;
    std::vector<ToonCurvePoint> points{
        { 0.00f, 0.08f },
        { 0.30f, 0.45f },
        { 0.65f, 1.00f },
    };

    float Evaluate(float t) const {
        if (points.empty()) return t;
        if (t <= points.front().x) return points.front().y;
        if (t >= points.back().x)  return points.back().y;

        for (size_t i = 0; i + 1 < points.size(); ++i) {
            const float x0 = points[i].x;
            const float x1 = points[i + 1].x;
            if (t <= x1) {
                if (!stepMode) {
                    const float span = (std::max)(x1 - x0, 1e-5f);
                    const float u    = std::clamp((t - x0) / span, 0.0f, 1.0f);
                    return points[i].y + (points[i + 1].y - points[i].y) * u;
                }
                constexpr float kFeather = 0.008f;
                const float distToNext = x1 - t;
                if (distToNext < kFeather) {
                    const float u = std::clamp(1.0f - distToNext / kFeather, 0.0f, 1.0f);
                    const float s = u * u * (3.0f - 2.0f * u);
                    return points[i].y + (points[i + 1].y - points[i].y) * s * 0.5f;
                }
                if (i > 0) {
                    const float distFromPrev = t - x0;
                    if (distFromPrev < kFeather) {
                        const float u   = std::clamp(distFromPrev / kFeather, 0.0f, 1.0f);
                        const float s   = u * u * (3.0f - 2.0f * u);
                        const float mid = (points[i - 1].y + points[i].y) * 0.5f;
                        return mid + (points[i].y - mid) * s;
                    }
                }
                return points[i].y;
            }
        }
        return points.back().y;
    }

    static ToonCurve MakeLinear() {
        return { false, { { 0.0f, 0.0f }, { 1.0f, 1.0f } } };
    }

    static ToonCurve MakeSteps(int steps) {
        ToonCurve c;
        c.stepMode = true;
        if (steps <= 2) {
            c.points = { { 0.0f, 0.0f }, { 0.40f, 1.0f } };
        } else if (steps == 3) {
            c.points = { { 0.0f, 0.08f }, { 0.30f, 0.45f }, { 0.65f, 1.0f } };
        } else {
            c.points = { { 0.0f, 0.05f }, { 0.22f, 0.30f }, { 0.48f, 0.62f }, { 0.75f, 1.0f } };
        }
        return c;
    }
};

/// ライティングレイヤー (LightingID 0..7) ごとの個別補正設定。
struct LightingLayerConfig {
    std::string       name = "Layer";
    float             directScale    = 1.0f;
    float             iblScale       = 1.0f;
    float             shadowStrength = 1.0f;
    float             pitchScale     = 1.0f;
    DirectX::XMFLOAT3 tintColor{ 1.0f, 1.0f, 1.0f };
};

/// 各レンダリングパス間で共有される描画リソースとフレーム状態。
struct RenderContext {
    static constexpr size_t kMaxLightingLayers = 8;
    ID3D11Device*           device        = nullptr;
    ID3D11DeviceContext*    context       = nullptr;
    ID3D11RenderTargetView* backBufferRtv = nullptr;
    UINT                    width         = 0;
    UINT                    height        = 0;

    // G-Buffer (MRT 4枚 + Depth)
    ColorTarget rt0AlbedoMetallic;   // R8G8B8A8_UNORM_SRGB: Albedo(RGB) / Metallic(A)
    ColorTarget rt1NormalRoughness;  // R16G16B16A16_FLOAT:  WorldNormal(RGB) / Roughness(A)
    ColorTarget rt2Ids;              // R8G8B8A8_UINT:       MaterialID(R) / LightingID(G) / OutlineMask(B) / MatIndex(A)
    ColorTarget rt3EntityId;         // R32_UINT:            EntityId (マウスピッキング用)
    DepthTarget depth;               // R24G8_TYPELESS

    // Shadow Map (R32_TYPELESS)
    DepthTarget shadowMap;
    UINT        shadowMapSize = 2048;

    // SSAO (R8_UNORM)
    ColorTarget ssaoRaw;
    ColorTarget ssaoBlurred;

    // シーン参照 (ミニ ECS)
    Scene* scene = nullptr;

    // シーンメッシュ参照（ShadowPass と GBufferPass で共有）
    const Mesh* sphereMesh       = nullptr;
    const Mesh* planeMesh        = nullptr;
    bool        debugShowUv      = false;

    // HDR Ping-Pong バッファ
    ColorTarget hdrA;                // R16G16B16A16_FLOAT
    ColorTarget hdrB;                // R16G16B16A16_FLOAT
    bool        hdrAIsCurrent = true;

    // Bloom / Diffusion 共用縮小バッファ
    ColorTarget bloomHalf;           // 1/2 解像度
    ColorTarget bloomQuarterA;       // 1/4 解像度
    ColorTarget bloomQuarterB;       // 1/4 解像度 (H/V ブラー用)

    // Volumetric Fog / God Rays 用縮小バッファ (1/2 解像度)
    ColorTarget fogHalfA;
    ColorTarget fogHalfB;

    // SMAA 用バッファ (フル解像度 LDR)
    ColorTarget ldrColor;
    ColorTarget smaaEdges;
    ColorTarget smaaWeights;

    ColorTarget& GetCurrentHDR() { return hdrAIsCurrent ? hdrA : hdrB; }
    ColorTarget& GetPreviousHDR() { return hdrAIsCurrent ? hdrB : hdrA; }
    void         SwapHDR() { hdrAIsCurrent = !hdrAIsCurrent; }

    // カメラ行列・位置・経過時間
    DirectX::XMFLOAT4X4 view{};
    DirectX::XMFLOAT4X4 proj{};
    DirectX::XMFLOAT4X4 viewProj{};
    DirectX::XMFLOAT4X4 invViewProj{};
    DirectX::XMFLOAT3   cameraPos{ 0.0f, 1.5f, -4.5f };
    float               nearZ = 0.1f;
    float               farZ  = 100.0f;
    float               time = 0.0f;

    // ライト配列（StructuredBuffer<LightData> へ転送）
    static constexpr size_t kMaxCookieTextures = 4;
    static constexpr size_t kMaxShadowMaps     = 20;
    static constexpr int    kCsmCascadeCount   = 3;
    std::vector<LightData>                 lights;
    std::vector<ID3D11ShaderResourceView*> cookieSrvs;
    DirectX::XMFLOAT4X4                    lightViewProj{};
    std::array<DirectX::XMFLOAT4X4, kMaxShadowMaps> shadowViewProjs{};
    int                    sunShadowIndex  = -1;
    int                    sunCascadeCount = 1;
    DirectX::XMFLOAT3      lightDir{ 0.577f, -0.577f, 0.577f }; // ShadowPass 用メインライト方向

    // IBL 設定
    float       iblIntensity = 1.0f;
    float       iblRotation  = 0.0f;
    bool        drawSkybox   = true;
    std::string hdrEnvPath;

    // 2.5D セルルック融合設定
    float             toonBlend            = 0.0f;
    float             toonThreshold        = 0.35f;
    float             toonSoftness         = 0.05f;
    float             toonShadowFloor      = 0.25f;
    float             toonIndirectSat      = 1.35f;
    DirectX::XMFLOAT3 toonShadowTint{ 0.75f, 0.80f, 1.05f };
    ToonCurve         toonDirectCurve          = ToonCurve::MakeSteps(3);
    ToonCurve         toonIndirectCurve        = ToonCurve::MakeSteps(3);
    bool              toonIndirectCurveEnabled = true;
    bool              toonCurveDirty           = true;

    // ライティングレイヤー (ID 0..7)
    std::array<LightingLayerConfig, kMaxLightingLayers> lightingLayers{{
        { "Stage / Env",  1.0f, 1.0f, 1.0f, 1.0f,  { 1.0f, 1.0f, 1.0f } },
        { "Character",    1.0f, 1.0f, 1.0f, 0.35f, { 1.0f, 1.0f, 1.0f } },
        { "Chara_Face",   1.0f, 1.0f, 1.0f, 0.35f, { 1.0f, 1.0f, 1.0f } },
        { "Chara_Hair",   1.0f, 1.0f, 1.0f, 0.35f, { 1.0f, 1.0f, 1.0f } },
        { "Accent / Prop",1.0f, 1.0f, 1.0f, 1.0f,  { 1.0f, 1.0f, 1.0f } },
        { "VFX",          1.0f, 1.0f, 1.0f, 1.0f,  { 1.0f, 1.0f, 1.0f } },
        { "Layer 6",      1.0f, 1.0f, 1.0f, 1.0f,  { 1.0f, 1.0f, 1.0f } },
        { "Layer 7",      1.0f, 1.0f, 1.0f, 1.0f,  { 1.0f, 1.0f, 1.0f } },
    }};

    // フレームごとのマテリアルインスタンス GPU テーブル（GBufferPass 構築 → LightingPass 転送）
    std::vector<MaterialInstanceData> materialInstances;

    // シャドウ設定
    bool  shadowEnabled    = true;
    float shadowBias       = 0.0008f;
    float shadowNormalBias = 0.02f;
    bool  shadowPcf        = true;
    bool  csmEnabled       = true;
    bool  csmVisualize     = false;
    std::array<float, 4> csmSplits{ 0.1f, 6.0f, 18.0f, 50.0f };

    // フラスタムカリング設定 & 統計
    bool frustumCullingEnabled = true;
    UINT gbufferDrawnCount     = 0;
    UINT gbufferCulledCount    = 0;
    UINT shadowDrawnCount      = 0;
    UINT shadowCulledCount     = 0;

    // Clustered Shading 設定
    bool clusteredShadingEnabled = true;
    bool clusterHeatmap          = false;

    // GPU プロファイラ結果
    std::vector<GpuPassTiming> gpuTimings;
    float                      totalGpuMs = 0.0f;

    // Forward 半透明パス用の共有 IBL / ライトバッファ参照 (LightingPass が毎フレーム設定)
    ID3D11ShaderResourceView* iblIrradianceSrv = nullptr;
    ID3D11ShaderResourceView* iblPrefilterSrv  = nullptr;
    ID3D11ShaderResourceView* iblBrdfLutSrv    = nullptr;
    ID3D11ShaderResourceView* lightBufferSrv   = nullptr;

    // SSAO 設定
    bool  ssaoEnabled = true;
    float ssaoRadius  = 0.5f;
    float ssaoBias    = 0.025f;
    float ssaoPower   = 1.5f;

    // 球体・床マテリアル調整用パラメータ
    DirectX::XMFLOAT3 sphereAlbedo{ 0.85f, 0.25f, 0.20f };
    float             sphereMetallic  = 0.1f;
    float             sphereRoughness = 0.35f;
    float             planeRoughness  = 0.25f;

    // SSR 設定
    float ssrMaxDistance  = 8.0f;
    float ssrStepSize     = 0.15f;
    float ssrThickness    = 0.30f;
    float ssrMaxRoughness = 0.65f;
    float ssrIntensity    = 1.0f;

    // アウトライン & スクリーンスペース・リムライト設定
    bool              outlineEnabled         = true;
    float             outlineThickness       = 1.5f;
    float             outlineDepthThreshold  = 0.15f;
    float             outlineNormalThreshold = 0.40f;
    DirectX::XMFLOAT3 outlineColor{ 0.08f, 0.05f, 0.08f };

    bool              rimEnabled        = true;
    float             rimOffsetPx       = 3.0f;
    float             rimDepthThreshold = 0.25f;
    float             rimIntensity      = 2.0f;
    DirectX::XMFLOAT3 rimColor{ 1.0f, 0.90f, 0.75f };

    // Bloom & ディフュージョンフィルター設定
    float bloomThreshold     = 1.0f;
    float bloomIntensity     = 0.6f;
    float diffusionIntensity = 0.15f;

    // Volumetric Fog / God Rays 設定
    bool              fogEnabled       = false;
    float             fogDensity       = 0.03f;
    float             fogScattering    = 1.2f;
    float             fogAnisotropy    = 0.65f;
    float             fogHeightFalloff = 0.12f;
    float             fogBaseHeight    = 0.0f;
    float             fogMaxDistance   = 35.0f;
    int               fogSteps         = 32;
    DirectX::XMFLOAT3 fogColor{ 0.55f, 0.70f, 0.90f };

    // カラーグレーディング / ビネット / 色収差設定
    float             gradeContrast       = 1.05f;
    float             gradeSaturation     = 1.05f;
    DirectX::XMFLOAT3 gradeTint{ 1.0f, 1.0f, 1.0f };
    float             vignetteIntensity   = 0.25f;
    float             chromaticAberration = 0.0025f;

    // SMAA 設定
    bool  smaaEnabled        = true;
    float smaaThreshold      = 0.08f;
    int   smaaMaxSearchSteps = 16;
    int   smaaDebugView      = 0; // 0: Final, 1: Edges, 2: Weights

    DebugViewMode debugView = DebugViewMode::Final;

    /// シャドウマップを初期化する。
    bool InitializeShadowMap(UINT size = 2048) {
        if (!device || size == 0) {
            return false;
        }
        shadowMapSize = size;
        return shadowMap.Create(device, size, size, true, static_cast<UINT>(kMaxShadowMaps));
    }

    /// 全レンダーターゲットを生成・リサイズする。
    bool ResizeTargets(UINT newWidth, UINT newHeight) {
        if (!device || newWidth == 0 || newHeight == 0) {
            return false;
        }
        width  = newWidth;
        height = newHeight;

        bool ok = true;
        ok &= rt0AlbedoMetallic.Create(device, width, height, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
        ok &= rt1NormalRoughness.Create(device, width, height, DXGI_FORMAT_R16G16B16A16_FLOAT);
        ok &= rt2Ids.Create(device, width, height, DXGI_FORMAT_R8G8B8A8_UINT);
        ok &= rt3EntityId.Create(device, width, height, DXGI_FORMAT_R32_UINT);
        ok &= depth.Create(device, width, height);
        ok &= ssaoRaw.Create(device, width, height, DXGI_FORMAT_R8_UNORM);
        ok &= ssaoBlurred.Create(device, width, height, DXGI_FORMAT_R8_UNORM);
        ok &= hdrA.Create(device, width, height, DXGI_FORMAT_R16G16B16A16_FLOAT);
        ok &= hdrB.Create(device, width, height, DXGI_FORMAT_R16G16B16A16_FLOAT);

        const UINT halfW = (std::max)(1u, width / 2);
        const UINT halfH = (std::max)(1u, height / 2);
        const UINT qtrW  = (std::max)(1u, width / 4);
        const UINT qtrH  = (std::max)(1u, height / 4);
        ok &= bloomHalf.Create(device, halfW, halfH, DXGI_FORMAT_R16G16B16A16_FLOAT);
        ok &= bloomQuarterA.Create(device, qtrW, qtrH, DXGI_FORMAT_R16G16B16A16_FLOAT);
        ok &= bloomQuarterB.Create(device, qtrW, qtrH, DXGI_FORMAT_R16G16B16A16_FLOAT);
        ok &= fogHalfA.Create(device, halfW, halfH, DXGI_FORMAT_R16G16B16A16_FLOAT);
        ok &= fogHalfB.Create(device, halfW, halfH, DXGI_FORMAT_R16G16B16A16_FLOAT);
        ok &= ldrColor.Create(device, width, height, DXGI_FORMAT_R8G8B8A8_UNORM);
        ok &= smaaEdges.Create(device, width, height, DXGI_FORMAT_R8G8_UNORM);
        ok &= smaaWeights.Create(device, width, height, DXGI_FORMAT_R8G8B8A8_UNORM);
        return ok;
    }

    /// RTV/DSV と SRV のバインドを解除し、リソースハザードを防止する。
    void ClearBindings() const {
        if (!context) {
            return;
        }
        context->OMSetRenderTargets(0, nullptr, nullptr);

        constexpr UINT kMaxSrvSlots = 20;
        std::array<ID3D11ShaderResourceView*, kMaxSrvSlots> nullSrvs{};
        context->PSSetShaderResources(0, kMaxSrvSlots, nullSrvs.data());
        context->VSSetShaderResources(0, kMaxSrvSlots, nullSrvs.data());
    }

    /// 指定スクリーン座標の EntityId を GPU から 1x1 コピーで読み取る。
    uint32_t PickEntityAt(int x, int y) const {
        if (!device || !context || !rt3EntityId.GetTexture() || width == 0 || height == 0) {
            return 0u;
        }
        if (!pickingStagingTex) {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width              = 1;
            desc.Height             = 1;
            desc.MipLevels          = 1;
            desc.ArraySize          = 1;
            desc.Format             = DXGI_FORMAT_R32_UINT;
            desc.SampleDesc.Count   = 1;
            desc.Usage              = D3D11_USAGE_STAGING;
            desc.CPUAccessFlags     = D3D11_CPU_ACCESS_READ;
            if (FAILED(device->CreateTexture2D(&desc, nullptr, pickingStagingTex.GetAddressOf()))) {
                return 0u;
            }
        }
        const UINT px = static_cast<UINT>(std::clamp(x, 0, static_cast<int>(width) - 1));
        const UINT py = static_cast<UINT>(std::clamp(y, 0, static_cast<int>(height) - 1));
        const D3D11_BOX box{ px, py, 0, px + 1, py + 1, 1 };
        context->CopySubresourceRegion(pickingStagingTex.Get(), 0, 0, 0, 0, rt3EntityId.GetTexture(), 0, &box);

        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(pickingStagingTex.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
            return 0u;
        }
        const uint32_t pickedId = *reinterpret_cast<const uint32_t*>(mapped.pData);
        context->Unmap(pickingStagingTex.Get(), 0);
        return pickedId;
    }

    mutable Microsoft::WRL::ComPtr<ID3D11Texture2D> pickingStagingTex;
};
