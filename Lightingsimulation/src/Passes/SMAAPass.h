#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <array>
#include "../Graphics/RenderPass.h"
#include "../Graphics/ShaderHotReload.h"

/// ポストプロセス・アンチエイリアシング (SMAA 3 パス) を行いバックバッファへ出力するパス。
class SMAAPass final : public RenderPass {
public:
    bool Initialize(ID3D11Device* device);
    void UpdateShaders(ID3D11Device* device);

    const char* GetName() const override { return "SMAAPass"; }
    void        Execute(RenderContext& ctx) override;

    std::array<const ShaderHotReload*, 4> GetShaders() const {
        return { &m_vs, &m_psEdges, &m_psWeights, &m_psBlend };
    }

private:
    struct alignas(16) SMAACB {
        DirectX::XMFLOAT2 texelSize;
        float             threshold;
        int               maxSearchSteps;
        int               debugView;
        DirectX::XMFLOAT3 pad;
    };

    ShaderHotReload m_vs;
    ShaderHotReload m_psEdges;
    ShaderHotReload m_psWeights;
    ShaderHotReload m_psBlend;

    Microsoft::WRL::ComPtr<ID3D11Buffer>            m_constantBuffer;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>      m_linearClampSampler;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>      m_pointClampSampler;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>   m_rasterizerState;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_depthStencilState;
};
