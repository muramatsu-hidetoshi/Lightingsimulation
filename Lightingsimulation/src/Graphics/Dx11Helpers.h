#pragma once

#include <d3d11.h>
#include <wrl/client.h>
#include <cstring>

namespace Dx11Helpers {

template <typename T>
inline bool CreateDynamicConstantBuffer(ID3D11Device* device, Microsoft::WRL::ComPtr<ID3D11Buffer>& outBuffer) {
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth      = sizeof(T);
    desc.Usage          = D3D11_USAGE_DYNAMIC;
    desc.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    return SUCCEEDED(device->CreateBuffer(&desc, nullptr, &outBuffer));
}

template <typename T>
inline void UpdateConstantBuffer(ID3D11DeviceContext* context, ID3D11Buffer* buffer, const T& data) {
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        std::memcpy(mapped.pData, &data, sizeof(T));
        context->Unmap(buffer, 0);
    }
}

/// 頂点バッファなしでフルスクリーントライアングル（3頂点）を描画する。
inline void DrawFullscreenTriangle(ID3D11DeviceContext* context) {
    context->IASetInputLayout(nullptr);
    context->IASetVertexBuffers(0, 0, nullptr, nullptr, nullptr);
    context->IASetIndexBuffer(nullptr, DXGI_FORMAT_R32_UINT, 0);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->Draw(3, 0);
}

} // namespace Dx11Helpers
