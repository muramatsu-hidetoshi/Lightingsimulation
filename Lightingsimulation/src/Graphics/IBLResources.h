#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <string>

/// Split-Sum IBL 用の環境マップ・Irradiance・Prefilter・BRDF LUT を保持するクラス。
class IBLResources {
public:
    static constexpr UINT  kEnvSize            = 512;
    static constexpr UINT  kIrradianceSize     = 32;
    static constexpr UINT  kBrdfLutSize        = 128;
    static constexpr UINT  kPrefilterMipLevels = 5;
    static constexpr float kMaxPrefilterLod    = static_cast<float>(kPrefilterMipLevels - 1);

    bool Initialize(ID3D11Device* device, ID3D11DeviceContext* context);
    bool LoadFromHdr(ID3D11Device* device, ID3D11DeviceContext* context, const std::string& filePath);
    bool ResetToProcedural(
        ID3D11Device* device,
        ID3D11DeviceContext* context,
        const DirectX::XMFLOAT3& sunDir = { 0.577f, -0.577f, 0.577f }
    );

    const std::string&        GetCurrentPath() const { return m_currentPath; }
    ID3D11ShaderResourceView* GetEnvMapSrv() const { return m_envSrv.Get(); }
    ID3D11ShaderResourceView* GetIrradianceSrv() const { return m_irradianceSrv.Get(); }
    ID3D11ShaderResourceView* GetPrefilterSrv() const { return m_prefilterSrv.Get(); }
    ID3D11ShaderResourceView* GetBrdfLutSrv() const { return m_brdfLutSrv.Get(); }

private:
    bool BakeIrradianceAndPrefilter(ID3D11Device* device, ID3D11DeviceContext* context);

    std::string m_currentPath;

    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_csEnv;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_csEquirect;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_csIrradiance;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_csPrefilter;
    Microsoft::WRL::ComPtr<ID3D11Buffer>        m_bakeCB;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>  m_linearClamp;

    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_envTex;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_irradianceTex;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_prefilterTex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_envSrv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_irradianceSrv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_prefilterSrv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_brdfLutSrv;
};
