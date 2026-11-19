#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <array>
#include <vector>
#include "RenderTarget.h"
#include "LightData.h"

class Mesh;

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

/// 各レンダリングパス間で共有される描画リソースとフレーム状態。
struct RenderContext {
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

    // シーンメッシュ参照（ShadowPass と GBufferPass で共有）
    const Mesh* sphereMesh = nullptr;
    const Mesh* planeMesh  = nullptr;

    // HDR Ping-Pong バッファ
    ColorTarget hdrA;                // R16G16B16A16_FLOAT
    ColorTarget hdrB;                // R16G16B16A16_FLOAT
    bool        hdrAIsCurrent = true;

    ColorTarget& GetCurrentHDR() { return hdrAIsCurrent ? hdrA : hdrB; }
    ColorTarget& GetPreviousHDR() { return hdrAIsCurrent ? hdrB : hdrA; }
    void         SwapHDR() { hdrAIsCurrent = !hdrAIsCurrent; }

    // カメラ行列・位置
    DirectX::XMFLOAT4X4 view{};
    DirectX::XMFLOAT4X4 proj{};
    DirectX::XMFLOAT4X4 viewProj{};
    DirectX::XMFLOAT4X4 invViewProj{};
    DirectX::XMFLOAT3   cameraPos{ 0.0f, 1.5f, -4.5f };

    // ライト配列（StructuredBuffer<LightData> へ転送）
    std::vector<LightData> lights;
    DirectX::XMFLOAT4X4    lightViewProj{};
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
    float             charaLightPitchScale = 0.35f;
    DirectX::XMFLOAT3 toonShadowTint{ 0.75f, 0.80f, 1.05f };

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

    // 球体マテリアル調整用パラメータ
    DirectX::XMFLOAT3 sphereAlbedo{ 0.85f, 0.25f, 0.20f };
    float             sphereMetallic  = 0.1f;
    float             sphereRoughness = 0.35f;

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
