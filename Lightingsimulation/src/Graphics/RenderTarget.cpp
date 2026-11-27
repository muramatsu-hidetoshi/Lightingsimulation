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

bool DepthTarget::Create(ID3D11Device* device, UINT width, UINT height, bool shadowMap, UINT arraySize) {
    Reset();
    if (!device || width == 0 || height == 0 || arraySize == 0) {
        return false;
    }

    m_arraySize = arraySize;
    const DXGI_FORMAT texFormat = shadowMap ? DXGI_FORMAT_R32_TYPELESS : DXGI_FORMAT_R24G8_TYPELESS;
    const DXGI_FORMAT dsvFormat = shadowMap ? DXGI_FORMAT_D32_FLOAT    : DXGI_FORMAT_D24_UNORM_S8_UINT;
    const DXGI_FORMAT srvFormat = shadowMap ? DXGI_FORMAT_R32_FLOAT    : DXGI_FORMAT_R24_UNORM_X8_TYPELESS;

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width            = width;
    desc.Height           = height;
    desc.MipLevels        = 1;
    desc.ArraySize        = arraySize;
    desc.Format           = texFormat;
    desc.SampleDesc.Count = 1;
    desc.Usage            = D3D11_USAGE_DEFAULT;
    desc.BindFlags        = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;

    HRESULT hr = device->CreateTexture2D(&desc, nullptr, &m_texture);
    if (FAILED(hr)) {
        return false;
    }

    if (arraySize == 1) {
        D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
        dsvDesc.Format        = dsvFormat;
        dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        hr = device->CreateDepthStencilView(m_texture.Get(), &dsvDesc, &m_dsv);
        if (FAILED(hr)) {
            Reset();
            return false;
        }
        m_sliceDsvs.push_back(m_dsv);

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
    } else {
        m_sliceDsvs.resize(arraySize);
        for (UINT i = 0; i < arraySize; ++i) {
            D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
            dsvDesc.Format                         = dsvFormat;
            dsvDesc.ViewDimension                  = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
            dsvDesc.Texture2DArray.MipSlice        = 0;
            dsvDesc.Texture2DArray.FirstArraySlice = i;
            dsvDesc.Texture2DArray.ArraySize       = 1;
            hr = device->CreateDepthStencilView(m_texture.Get(), &dsvDesc, &m_sliceDsvs[i]);
            if (FAILED(hr)) {
                Reset();
                return false;
            }
        }
        m_dsv = m_sliceDsvs[0];

        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format                         = srvFormat;
        srvDesc.ViewDimension                  = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        srvDesc.Texture2DArray.MostDetailedMip = 0;
        srvDesc.Texture2DArray.MipLevels       = 1;
        srvDesc.Texture2DArray.FirstArraySlice = 0;
        srvDesc.Texture2DArray.ArraySize       = arraySize;
        hr = device->CreateShaderResourceView(m_texture.Get(), &srvDesc, &m_srv);
        if (FAILED(hr)) {
            Reset();
            return false;
        }

        // ImGui 等の 2D SRV プレビュー用にスライス 0 をコピーする 2D テクスチャを用意
        D3D11_TEXTURE2D_DESC prevDesc = desc;
        prevDesc.ArraySize = 1;
        prevDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (SUCCEEDED(device->CreateTexture2D(&prevDesc, nullptr, &m_previewTex))) {
            D3D11_SHADER_RESOURCE_VIEW_DESC prevSrvDesc{};
            prevSrvDesc.Format                    = srvFormat;
            prevSrvDesc.ViewDimension             = D3D11_SRV_DIMENSION_TEXTURE2D;
            prevSrvDesc.Texture2D.MipLevels       = 1;
            prevSrvDesc.Texture2D.MostDetailedMip = 0;
            device->CreateShaderResourceView(m_previewTex.Get(), &prevSrvDesc, &m_previewSrv);
        }
    }

    return true;
}

void DepthTarget::UpdatePreview(ID3D11DeviceContext* context) {
    if (context && m_previewTex && m_texture) {
        context->CopySubresourceRegion(m_previewTex.Get(), 0, 0, 0, 0, m_texture.Get(), 0, nullptr);
    }
}

void DepthTarget::Reset() {
    m_previewSrv.Reset();
    m_previewTex.Reset();
    m_srv.Reset();
    m_dsv.Reset();
    m_sliceDsvs.clear();
    m_texture.Reset();
    m_arraySize = 1;
}
