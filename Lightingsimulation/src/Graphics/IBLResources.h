#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>

/// Split-Sum IBL 用の環境マップ・Irradiance・Prefilter・BRDF LUT を保持するクラス。
class IBLResources {
public:
    static constexpr UINT  kPrefilterMipLevels = 5;
    static constexpr float kMaxPrefilterLod    = static_cast<float>(kPrefilterMipLevels - 1);

    bool Initialize(ID3D11Device* device, ID3D11DeviceContext* context);

    ID3D11ShaderResourceView* GetEnvMapSrv() const { return m_envSrv.Get(); }
    ID3D11ShaderResourceView* GetIrradianceSrv() const { return m_irradianceSrv.Get(); }
    ID3D11ShaderResourceView* GetPrefilterSrv() const { return m_prefilterSrv.Get(); }
    ID3D11ShaderResourceView* GetBrdfLutSrv() const { return m_brdfLutSrv.Get(); }

private:
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_envSrv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_irradianceSrv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_prefilterSrv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_brdfLutSrv;
};
