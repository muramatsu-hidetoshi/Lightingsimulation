#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <array>
#include "../Graphics/RenderPass.h"
#include "../Graphics/ShaderHotReload.h"

/// HDR バッファ（または G-Buffer デバッグビュー）をトーンマップ＋ガンマ補正してバックバッファへ出力するパス。
class ToneMapPass final : public RenderPass {
public:
    float exposure = 1.0f;

    bool Initialize(ID3D11Device* device);
    void UpdateShaders(ID3D11Device* device);

    const char* GetName() const override { return "ToneMapPass"; }
    void        Execute(RenderContext& ctx) override;

    std::array<const ShaderHotReload*, 2> GetShaders() const {
        return { &m_vs, &m_ps };
    }

private:
    struct alignas(16) ToneMapCB {
        int               debugViewMode;
        float             exposure;
        float             contrast;
        float             saturation;
        DirectX::XMFLOAT3 colorTint;
        float             vignetteIntensity;
        float             chromaticAberration;
        DirectX::XMFLOAT3 pad;
    };

    ShaderHotReload m_vs;
    ShaderHotReload m_ps;

    Microsoft::WRL::ComPtr<ID3D11Buffer>            m_constantBuffer;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>      m_linearClampSampler;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>   m_rasterizerState;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_depthStencilState;
};
