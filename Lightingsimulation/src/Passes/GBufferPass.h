#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <array>
#include "../Graphics/RenderPass.h"
#include "../Graphics/ShaderHotReload.h"

class Mesh;

/// モデル・球体・床を G-Buffer (MRT 3枚 + Depth) へ描画するパス。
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
        DirectX::XMFLOAT4X4 worldInvTranspose;
        DirectX::XMFLOAT4   albedoMetallic;
        DirectX::XMFLOAT4   uvTransform;
        float               roughness;
        UINT                materialId;
        UINT                lightingId;
        UINT                outlineMask;
        UINT                useChecker;
        UINT                useTextures;
        float               hologramDither;
        UINT                materialIndex;
        UINT                entityId;
        DirectX::XMFLOAT3   objPad;
    };

    struct alignas(16) BoneCB {
        UINT                hasSkinning = 0;
        DirectX::XMFLOAT3   pad{};
        DirectX::XMFLOAT4X4 boneMatrices[256]{};
    };

    bool CreateDefaultTextures(ID3D11Device* device);

    void SetPerObjectConstants(
        ID3D11DeviceContext* context,
        const DirectX::XMFLOAT4X4& world,
        const DirectX::XMFLOAT4X4& worldInvTranspose,
        const DirectX::XMFLOAT3& albedo,
        float metallic,
        float roughness,
        UINT materialId,
        UINT lightingId,
        UINT outlineMask,
        bool useChecker,
        UINT useTextures,
        float hologramDither = 0.0f,
        UINT materialIndex = 0u,
        UINT entityId = 0u,
        const DirectX::XMFLOAT2& uvScale = { 1.0f, 1.0f },
        const DirectX::XMFLOAT2& uvOffset = { 0.0f, 0.0f }
    );

    ShaderHotReload m_vs;
    ShaderHotReload m_ps;

    Microsoft::WRL::ComPtr<ID3D11InputLayout>        m_inputLayout;
    Microsoft::WRL::ComPtr<ID3D11Buffer>             m_perFrameCB;
    Microsoft::WRL::ComPtr<ID3D11Buffer>             m_perObjectCB;
    Microsoft::WRL::ComPtr<ID3D11Buffer>             m_boneCB;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>    m_rasterizerState;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState>  m_depthStencilState;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>       m_linearWrapSampler;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_whiteSrv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_flatNormalSrv;
};
