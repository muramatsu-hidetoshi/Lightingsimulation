#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <array>
#include "../Graphics/RenderPass.h"
#include "../Graphics/ShaderHotReload.h"

/// G-Buffer (Depth + Normal) から SSAO を生成し、Bilateral Blur でノイズ除去するパス。
class SSAOPass final : public RenderPass {
public:
    bool Initialize(ID3D11Device* device);
    void UpdateShaders(ID3D11Device* device);

    const char* GetName() const override { return "SSAOPass"; }
    void        Execute(RenderContext& ctx) override;

    std::array<const ShaderHotReload*, 3> GetShaders() const {
        return { &m_vs, &m_psSsao, &m_psBlur };
    }

private:
    struct alignas(16) SsaoCB {
        DirectX::XMFLOAT4X4 view;
        DirectX::XMFLOAT4X4 proj;
        DirectX::XMFLOAT4X4 invProj;
        DirectX::XMFLOAT4   samples[16];
        DirectX::XMFLOAT2   noiseScale;
        float               radius;
        float               bias;
        float               power;
        DirectX::XMFLOAT3   pad;
    };

    bool CreateKernelAndNoise(ID3D11Device* device);

    ShaderHotReload m_vs;
    ShaderHotReload m_psSsao;
    ShaderHotReload m_psBlur;

    std::array<DirectX::XMFLOAT4, 16>                m_kernel{};
    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_noiseTexture;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_noiseSrv;
    Microsoft::WRL::ComPtr<ID3D11Buffer>             m_constantBuffer;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>       m_pointClampSampler;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>       m_pointWrapSampler;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>    m_rasterizerState;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState>  m_depthStencilState;
};
