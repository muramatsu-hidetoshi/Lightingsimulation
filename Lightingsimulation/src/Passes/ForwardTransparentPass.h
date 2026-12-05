#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <array>
#include "../Graphics/RenderPass.h"
#include "../Graphics/ShaderHotReload.h"

/// G-Buffer でスキップされた半透明マテリアルを深度テスト付きでアルファブレンド描画するフォワードパス。
class ForwardTransparentPass final : public RenderPass {
public:
    bool Initialize(ID3D11Device* device);
    void UpdateShaders(ID3D11Device* device);

    const char* GetName() const override { return "ForwardTransparent"; }
    void        Execute(RenderContext& ctx) override;

    std::array<const ShaderHotReload*, 2> GetShaders() const {
        return { &m_vs, &m_ps };
    }

private:
    struct alignas(16) PerFrameCB {
        DirectX::XMFLOAT4X4 viewProj;
        DirectX::XMFLOAT3   cameraPos;
        UINT                lightCount;
        float               iblIntensity;
        float               iblRotation;
        float               maxPrefilterLod;
        float               pad;
    };

    struct alignas(16) PerObjectCB {
        DirectX::XMFLOAT4X4 world;
        DirectX::XMFLOAT4X4 worldInvTranspose;
        DirectX::XMFLOAT4   albedoMetallic;
        DirectX::XMFLOAT4   uvTransform;
        float               roughness;
        float               opacity;
        UINT                useTextures;
        UINT                pad;
    };

    struct alignas(16) BoneCB {
        UINT                hasSkinning = 0;
        DirectX::XMFLOAT3   pad{};
        DirectX::XMFLOAT4X4 boneMatrices[256]{};
    };

    ShaderHotReload m_vs;
    ShaderHotReload m_ps;

    Microsoft::WRL::ComPtr<ID3D11InputLayout>              m_inputLayout;
    Microsoft::WRL::ComPtr<ID3D11Buffer>                   m_perFrameCB;
    Microsoft::WRL::ComPtr<ID3D11Buffer>                   m_perObjectCB;
    Microsoft::WRL::ComPtr<ID3D11Buffer>                   m_boneCB;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>       m_whiteSrv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>       m_flatNormalSrv;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>             m_linearWrapSampler;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>             m_linearClampSampler;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>          m_rasterizerState;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState>        m_depthStencilState;
    Microsoft::WRL::ComPtr<ID3D11BlendState>               m_blendState;
};
