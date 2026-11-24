#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <array>
#include "../Graphics/RenderPass.h"
#include "../Graphics/ShaderHotReload.h"

/// ライト視点の深度マップ (R32_TYPELESS) を生成するシャドウパス。
class ShadowPass final : public RenderPass {
public:
    bool Initialize(ID3D11Device* device);
    void UpdateShaders(ID3D11Device* device);

    const char* GetName() const override { return "ShadowPass"; }
    void        Execute(RenderContext& ctx) override;

    std::array<const ShaderHotReload*, 1> GetShaders() const {
        return { &m_vs };
    }

private:
    struct alignas(16) ShadowCB {
        DirectX::XMFLOAT4X4 lightViewProj;
        DirectX::XMFLOAT4X4 world;
    };

    struct alignas(16) BoneCB {
        UINT                hasSkinning = 0;
        DirectX::XMFLOAT3   pad{};
        DirectX::XMFLOAT4X4 boneMatrices[256]{};
    };

    ShaderHotReload m_vs;

    Microsoft::WRL::ComPtr<ID3D11InputLayout>       m_inputLayout;
    Microsoft::WRL::ComPtr<ID3D11Buffer>            m_constantBuffer;
    Microsoft::WRL::ComPtr<ID3D11Buffer>            m_boneCB;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>   m_rasterizerState;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_depthStencilState;
};
