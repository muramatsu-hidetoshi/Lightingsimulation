#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <algorithm>
#include <array>
#include <vector>
#include "RenderTarget.h"
#include "LightData.h"
#include "Material.h"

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

    // G-Buffer (MRT 3枚 + Depth)
    ColorTarget rt0AlbedoMetallic;   // R8G8B8A8_UNORM_SRGB: Albedo(RGB) / Metallic(A)
    ColorTarget rt1NormalRoughness;  // R16G16B16A16_FLOAT:  WorldNormal(RGB) / Roughness(A)
    ColorTarget rt2Ids;              // R8G8B8A8_UINT:       MaterialID(R) / LightingID(G) / OutlineMask(B)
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

    ColorTarget& GetCurrentHDR() { return hdrAIsCurrent ? hdrA : hdrB; }
    ColorTarget& GetPreviousHDR() { return hdrAIsCurrent ? hdrB : hdrA; }
    void         SwapHDR() { hdrAIsCurrent = !hdrAIsCurrent; }

    // カメラ行列・位置・経過時間
    DirectX::XMFLOAT4X4 view{};
    DirectX::XMFLOAT4X4 proj{};
    DirectX::XMFLOAT4X4 viewProj{};
    DirectX::XMFLOAT4X4 invViewProj{};
    DirectX::XMFLOAT3   cameraPos{ 0.0f, 1.5f, -4.5f };
    float               time = 0.0f;

    // ライト配列（StructuredBuffer<LightData> へ転送）
    static constexpr size_t kMaxCookieTextures = 4;
    std::vector<LightData>                 lights;
    std::vector<ID3D11ShaderResourceView*> cookieSrvs;
    DirectX::XMFLOAT4X4                    lightViewProj{};
    DirectX::XMFLOAT3      lightDir{ 0.577f, -0.577f, 0.577f }; // ShadowPass 用メインライト方向

    // IBL 設定
    float iblIntensity = 1.0f;
    bool  drawSkybox   = true;

    // 2.5D セルルック融合設定
    float             toonBlend            = 0.0f;
    float             toonThreshold        = 0.35f;
    float             toonSoftness         = 0.05f;
    float             toonShadowFloor      = 0.25f;
    float             toonIndirectSat      = 1.35f;
    DirectX::XMFLOAT3 toonShadowTint{ 0.75f, 0.80f, 1.05f };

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

    // カラーグレーディング / ビネット / 色収差設定
    float             gradeContrast       = 1.05f;
    float             gradeSaturation     = 1.05f;
    DirectX::XMFLOAT3 gradeTint{ 1.0f, 1.0f, 1.0f };
    float             vignetteIntensity   = 0.25f;
    float             chromaticAberration = 0.0025f;

    DebugViewMode debugView = DebugViewMode::Final;

    /// シャドウマップを初期化する。
    bool InitializeShadowMap(UINT size = 2048) {
        if (!device || size == 0) {
            return false;
        }
        shadowMapSize = size;
        return shadowMap.Create(device, size, size, true);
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
        return ok;
    }

    /// RTV/DSV と SRV のバインドを解除し、リソースハザードを防止する。
    void ClearBindings() const {
        if (!context) {
            return;
        }
        context->OMSetRenderTargets(0, nullptr, nullptr);

        constexpr UINT kMaxSrvSlots = 16;
        std::array<ID3D11ShaderResourceView*, kMaxSrvSlots> nullSrvs{};
        context->PSSetShaderResources(0, kMaxSrvSlots, nullSrvs.data());
        context->VSSetShaderResources(0, kMaxSrvSlots, nullSrvs.data());
    }
};
