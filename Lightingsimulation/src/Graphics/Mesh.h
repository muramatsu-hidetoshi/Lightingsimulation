#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>

/// メッシュ共通の頂点レイアウト。
struct Vertex {
    DirectX::XMFLOAT3 position;
    DirectX::XMFLOAT3 normal;
    DirectX::XMFLOAT2 uv;
};

/// 頂点バッファ・インデックスバッファを保持するメッシュ。
class Mesh {
public:
    static Mesh CreateSphere(ID3D11Device* device, float radius = 1.0f, UINT slices = 48, UINT stacks = 24);
    static Mesh CreatePlane(ID3D11Device* device, float width = 12.0f, float depth = 12.0f);

    void Draw(ID3D11DeviceContext* context) const;
    bool IsValid() const { return m_vertexBuffer && m_indexBuffer && m_indexCount > 0; }

private:
    bool CreateBuffers(
        ID3D11Device* device,
        const Vertex* vertices,
        UINT vertexCount,
        const UINT* indices,
        UINT indexCount
    );

    Microsoft::WRL::ComPtr<ID3D11Buffer> m_vertexBuffer;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_indexBuffer;
    UINT                                 m_indexCount = 0;
};
