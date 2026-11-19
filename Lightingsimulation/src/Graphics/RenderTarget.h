#pragma once

#include <d3d11.h>
#include <wrl/client.h>

/// カラーバッファ（RTV + SRV）を管理するレンダーターゲット。
class ColorTarget {
public:
    bool Create(ID3D11Device* device, UINT width, UINT height, DXGI_FORMAT format);
    void Reset();

    ID3D11Texture2D*        GetTexture() const { return m_texture.Get(); }
    ID3D11RenderTargetView* GetRtv() const { return m_rtv.Get(); }
    ID3D11ShaderResourceView* GetSrv() const { return m_srv.Get(); }
    DXGI_FORMAT             GetFormat() const { return m_format; }

private:
    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_texture;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView>   m_rtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_srv;
    DXGI_FORMAT                                      m_format = DXGI_FORMAT_UNKNOWN;
};

/// 深度ステンシルバッファ（DSV + 深度読み出し用 SRV）を管理する。
/// shadowMap=true の場合は R32_TYPELESS (D32_FLOAT / R32_FLOAT) で作成する。
class DepthTarget {
public:
    bool Create(ID3D11Device* device, UINT width, UINT height, bool shadowMap = false);
    void Reset();

    ID3D11Texture2D*          GetTexture() const { return m_texture.Get(); }
    ID3D11DepthStencilView*   GetDsv() const { return m_dsv.Get(); }
    ID3D11ShaderResourceView* GetSrv() const { return m_srv.Get(); }

private:
    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_texture;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView>   m_dsv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_srv;
};
