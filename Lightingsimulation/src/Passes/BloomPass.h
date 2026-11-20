#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <array>
#include "../Graphics/RenderPass.h"
#include "../Graphics/ShaderHotReload.h"

/// 縮小ブラーを共用して Bloom（加算）とディフュージョンフィルター（Screen合成）を適用するパス。
class BloomPass final : public RenderPass {
public:
    bool Initialize(ID3D11Device* device);
    void UpdateShaders(ID3D11Device* device);

    const char* GetName() const override { return "BloomPass"; }
    void        Execute(RenderContext& ctx) override;

    std::array<const ShaderHotReload*, 5> GetShaders() const {
        return { &m_vs, &m_psDownsample, &m_psBlurH, &m_psBlurV, &m_psComposite };
    }

private:
    struct alignas(16) BloomCB {
        DirectX::XMFLOAT2 texelSize;
        float             threshold;
        float             bloomIntensity;
        float             diffusionIntensity;
        DirectX::XMFLOAT3 pad;
    };

    ShaderHotReload m_vs;
    ShaderHotReload m_psDownsample;
    ShaderHotReload m_psBlurH;
    ShaderHotReload m_psBlurV;
    ShaderHotReload m_psComposite;

    Microsoft::WRL::ComPtr<ID3D11Buffer>            m_constantBuffer;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>      m_linearClampSampler;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>   m_rasterizerState;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_depthStencilState;
};
