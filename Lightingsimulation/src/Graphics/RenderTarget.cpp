#include "RenderTarget.h"

bool ColorTarget::Create(ID3D11Device* device, UINT width, UINT height, DXGI_FORMAT format) {
    Reset();
    if (!device || width == 0 || height == 0) {
        return false;
    }

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width            = width;
    desc.Height           = height;
    desc.MipLevels        = 1;
    desc.ArraySize        = 1;
    desc.Format           = format;
    desc.SampleDesc.Count = 1;
    desc.Usage            = D3D11_USAGE_DEFAULT;
    desc.BindFlags        = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

    HRESULT hr = device->CreateTexture2D(&desc, nullptr, &m_texture);
    if (FAILED(hr)) {
        return false;
    }

    hr = device->CreateRenderTargetView(m_texture.Get(), nullptr, &m_rtv);
    if (FAILED(hr)) {
        Reset();
        return false;
    }

    hr = device->CreateShaderResourceView(m_texture.Get(), nullptr, &m_srv);
    if (FAILED(hr)) {
        Reset();
        return false;
    }

    m_format = format;
    return true;
}

void ColorTarget::Reset() {
    m_srv.Reset();
    m_rtv.Reset();
    m_texture.Reset();
    m_format = DXGI_FORMAT_UNKNOWN;
}

bool DepthTarget::Create(ID3D11Device* device, UINT width, UINT height, bool shadowMap) {
    Reset();
    if (!device || width == 0 || height == 0) {
        return false;
    }

    const DXGI_FORMAT texFormat = shadowMap ? DXGI_FORMAT_R32_TYPELESS : DXGI_FORMAT_R24G8_TYPELESS;
    const DXGI_FORMAT dsvFormat = shadowMap ? DXGI_FORMAT_D32_FLOAT    : DXGI_FORMAT_D24_UNORM_S8_UINT;
    const DXGI_FORMAT srvFormat = shadowMap ? DXGI_FORMAT_R32_FLOAT    : DXGI_FORMAT_R24_UNORM_X8_TYPELESS;

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width            = width;
    desc.Height           = height;
    desc.MipLevels        = 1;
    desc.ArraySize        = 1;
    desc.Format           = texFormat;
    desc.SampleDesc.Count = 1;
    desc.Usage            = D3D11_USAGE_DEFAULT;
    desc.BindFlags        = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;

    HRESULT hr = device->CreateTexture2D(&desc, nullptr, &m_texture);
    if (FAILED(hr)) {
        return false;
    }

    D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
    dsvDesc.Format        = dsvFormat;
    dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    hr = device->CreateDepthStencilView(m_texture.Get(), &dsvDesc, &m_dsv);
    if (FAILED(hr)) {
        Reset();
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format                    = srvFormat;
    srvDesc.ViewDimension             = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels       = 1;
    srvDesc.Texture2D.MostDetailedMip = 0;
    hr = device->CreateShaderResourceView(m_texture.Get(), &srvDesc, &m_srv);
    if (FAILED(hr)) {
        Reset();
        return false;
    }

    return true;
}

void DepthTarget::Reset() {
    m_srv.Reset();
    m_dsv.Reset();
    m_texture.Reset();
}
