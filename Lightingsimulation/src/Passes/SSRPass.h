#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <array>
#include "../Graphics/RenderPass.h"
#include "../Graphics/ShaderHotReload.h"

/// HDR バッファと G-Buffer を参照してスクリーンスペース反射 (SSR) を合成するパス。
class SSRPass final : public RenderPass {
public:
    bool Initialize(ID3D11Device* device);
    void UpdateShaders(ID3D11Device* device);

    const char* GetName() const override { return "SSRPass"; }
    void        Execute(RenderContext& ctx) override;

    std::array<const ShaderHotReload*, 2> GetShaders() const {
        return { &m_vs, &m_ps };
    }

private:
    struct alignas(16) SsrCB {
        DirectX::XMFLOAT4X4 view;
        DirectX::XMFLOAT4X4 proj;
        DirectX::XMFLOAT4X4 invProj;
        DirectX::XMFLOAT2   screenSize;
        float               maxDistance;
        float               stepSize;
        float               thickness;
        float               maxRoughness;
        float               intensity;
        float               pad;
    };

    ShaderHotReload m_vs;
    ShaderHotReload m_ps;

    Microsoft::WRL::ComPtr<ID3D11Buffer>            m_constantBuffer;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>      m_linearClampSampler;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>      m_pointClampSampler;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>   m_rasterizerState;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_depthStencilState;
};
