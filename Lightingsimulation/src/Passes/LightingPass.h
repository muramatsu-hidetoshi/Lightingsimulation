#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <array>
#include "../Graphics/RenderPass.h"
#include "../Graphics/RenderContext.h"
#include "../Graphics/ShaderHotReload.h"
#include "../Graphics/IBLResources.h"

/// G-Buffer を参照して HDR バッファへ PBR ライティング結果（複数ライト + Split-Sum IBL）を出力するパス。
class LightingPass final : public RenderPass {
public:
    static constexpr UINT kMaxLights            = 64;
    static constexpr UINT kMaxMaterialInstances = 256;

    bool Initialize(ID3D11Device* device, ID3D11DeviceContext* context);
    void UpdateShaders(ID3D11Device* device);

    const char* GetName() const override { return "LightingPass"; }
    void        Execute(RenderContext& ctx) override;

    IBLResources& GetIBL() { return m_ibl; }

    std::array<const ShaderHotReload*, 2> GetShaders() const {
        return { &m_vs, &m_ps };
    }

private:
    struct alignas(16) LightingCB {
        DirectX::XMFLOAT4X4 invViewProj;
        DirectX::XMFLOAT4X4 shadowViewProjs[RenderContext::kMaxShadowMaps];
        DirectX::XMFLOAT3   cameraPos;
        UINT                lightCount;
        float               shadowBias;
        float               shadowNormalBias;
        int                 shadowEnabled;
        int                 shadowPcf;
        float               shadowMapSize;
        int                 ssaoEnabled;
        float               iblIntensity;
        int                 drawSkybox;
        float               maxPrefilterLod;
        float               toonBlend;
        float               toonThreshold;
        float               toonSoftness;
        float               toonShadowFloor;
        float               toonIndirectSat;
        int                 toonIndirectCurveEnabled;
        float               pad2;
        DirectX::XMFLOAT3   toonShadowTint;
        float               pad3;

        DirectX::XMFLOAT4X4 view;
        float               time;
        float               iblRotation;
        DirectX::XMFLOAT2   padEnd;

        DirectX::XMFLOAT4   layerScale[8]; // x: direct, y: ibl, z: shadow, w: pitch
        DirectX::XMFLOAT4   layerTint[8];  // xyz: tint
    };

    ShaderHotReload m_vs;
    ShaderHotReload m_ps;
    IBLResources    m_ibl;

    Microsoft::WRL::ComPtr<ID3D11Buffer>             m_constantBuffer;
    Microsoft::WRL::ComPtr<ID3D11Buffer>             m_lightBuffer;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_lightBufferSrv;
    Microsoft::WRL::ComPtr<ID3D11Buffer>             m_materialBuffer;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_materialBufferSrv;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_toonRampTex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_toonRampSrv;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>       m_shadowSampler;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>       m_linearClampSampler;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>    m_rasterizerState;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState>  m_depthStencilState;
};
