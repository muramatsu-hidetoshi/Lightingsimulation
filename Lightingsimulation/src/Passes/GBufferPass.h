#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <array>
#include "../Graphics/RenderPass.h"
#include "../Graphics/ShaderHotReload.h"
#include "../Graphics/Mesh.h"

/// 球体と床を G-Buffer (MRT 3枚 + Depth) へ描画するパス。
class GBufferPass final : public RenderPass {
public:
    bool Initialize(ID3D11Device* device);
    void UpdateShaders(ID3D11Device* device);

    const char* GetName() const override { return "GBufferPass"; }
    void        Execute(RenderContext& ctx) override;

    std::array<const ShaderHotReload*, 2> GetShaders() const {
        return { &m_vs, &m_ps };
    }

private:
    struct alignas(16) PerFrameCB {
        DirectX::XMFLOAT4X4 viewProj;
    };

    struct alignas(16) PerObjectCB {
        DirectX::XMFLOAT4X4 world;
        DirectX::XMFLOAT4   albedoMetallic;
        float               roughness;
        UINT                materialId;
        UINT                lightingId;
        UINT                outlineMask;
        UINT                useChecker;
        DirectX::XMFLOAT3   pad;
    };

    void DrawMesh(
        ID3D11DeviceContext* context,
        const Mesh& mesh,
        const DirectX::XMMATRIX& world,
        const DirectX::XMFLOAT3& albedo,
        float metallic,
        float roughness,
        UINT materialId,
        UINT lightingId,
        UINT outlineMask,
        bool useChecker
    );

    ShaderHotReload m_vs;
    ShaderHotReload m_ps;

    Microsoft::WRL::ComPtr<ID3D11InputLayout>       m_inputLayout;
    Microsoft::WRL::ComPtr<ID3D11Buffer>            m_perFrameCB;
    Microsoft::WRL::ComPtr<ID3D11Buffer>            m_perObjectCB;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>   m_rasterizerState;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_depthStencilState;
};
