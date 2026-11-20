#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <array>
#include "../Graphics/RenderPass.h"
#include "../Graphics/ShaderHotReload.h"

/// HDR バッファ上でアウトラインとスクリーンスペース・リムライトを合成するパス。
class EdgeRimPass final : public RenderPass {
public:
    bool Initialize(ID3D11Device* device);
    void UpdateShaders(ID3D11Device* device);

    const char* GetName() const override { return "EdgeRimPass"; }
    void        Execute(RenderContext& ctx) override;

    std::array<const ShaderHotReload*, 2> GetShaders() const {
        return { &m_vs, &m_ps };
    }

private:
    struct alignas(16) EdgeRimCB {
        DirectX::XMFLOAT4X4 view;
        DirectX::XMFLOAT4X4 invProj;
        DirectX::XMFLOAT2   screenSize;
        float               outlineThickness;
        float               outlineDepthThreshold;
        float               outlineNormalThreshold;
        int                 outlineEnabled;
        float               rimOffsetPx;
        float               rimDepthThreshold;
        DirectX::XMFLOAT3   outlineColor;
        float               rimIntensity;
        DirectX::XMFLOAT3   rimColor;
        int                 rimEnabled;
        DirectX::XMFLOAT3   mainLightDir;
        float               pad;
    };

    ShaderHotReload m_vs;
    ShaderHotReload m_ps;

    Microsoft::WRL::ComPtr<ID3D11Buffer>            m_constantBuffer;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>      m_pointClampSampler;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>   m_rasterizerState;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_depthStencilState;
};
