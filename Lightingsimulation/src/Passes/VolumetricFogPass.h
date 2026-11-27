#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <array>
#include "../Graphics/RenderPass.h"
#include "../Graphics/RenderContext.h"
#include "../Graphics/ShaderHotReload.h"

/// 1/2 解像度レイマーチングによる Volumetric Fog / God Rays パス。
class VolumetricFogPass final : public RenderPass {
public:
    static constexpr UINT kMaxFogLights = 16;

    bool Initialize(ID3D11Device* device);
    void UpdateShaders(ID3D11Device* device);

    const char* GetName() const override { return "VolumetricFogPass"; }
    void        Execute(RenderContext& ctx) override;

    std::array<const ShaderHotReload*, 5> GetShaders() const {
        return { &m_vs, &m_psRayMarch, &m_psBlurH, &m_psBlurV, &m_psComposite };
    }

private:
    struct alignas(16) FogCB {
        DirectX::XMFLOAT4X4 invViewProj;
        DirectX::XMFLOAT4X4 lightViewProj;
        DirectX::XMFLOAT4X4 shadowViewProjs[RenderContext::kMaxShadowMaps];
        DirectX::XMFLOAT3   cameraPos;
        float               density;
        DirectX::XMFLOAT3   sunDir;
        float               scattering;
        DirectX::XMFLOAT3   sunColor;
        float               anisotropy;
        DirectX::XMFLOAT3   fogColor;
        float               heightFalloff;
        float               baseHeight;
        float               maxDistance;
        int                 steps;
        UINT                lightCount;
        DirectX::XMFLOAT2   texelSize;
        int                 shadowEnabled;
        int                 sunShadowIndex;
    };

    ShaderHotReload m_vs;
    ShaderHotReload m_psRayMarch;
    ShaderHotReload m_psBlurH;
    ShaderHotReload m_psBlurV;
    ShaderHotReload m_psComposite;

    Microsoft::WRL::ComPtr<ID3D11Buffer>             m_constantBuffer;
    Microsoft::WRL::ComPtr<ID3D11Buffer>             m_lightBuffer;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_lightBufferSrv;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>       m_shadowSampler;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>       m_linearClampSampler;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>    m_rasterizerState;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState>  m_depthStencilState;
};
