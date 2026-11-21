#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <vector>

/// メッシュ共通の頂点レイアウト。
struct Vertex {
    DirectX::XMFLOAT3 position;
    DirectX::XMFLOAT3 normal;
    DirectX::XMFLOAT2 uv;
    DirectX::XMFLOAT4 tangent; // xyz: 接線, w: 従接線符号 (+1 / -1)
};

/// モデル内のマテリアル単位の描画範囲。
struct SubMesh {
    UINT startIndex    = 0;
    UINT indexCount    = 0;
    UINT materialIndex = 0;
};

/// モデルのマテリアルと PBR テクスチャ SRV。
struct ModelMaterial {
    DirectX::XMFLOAT3 baseColor{ 1.0f, 1.0f, 1.0f };
    float             metallicFactor  = 1.0f;
    float             roughnessFactor = 1.0f;

    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> albedoSrv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> normalSrv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> metallicRoughnessSrv;
};

/// 頂点バッファ・インデックスバッファ・サブメッシュを保持するメッシュ。
class Mesh {
public:
    static Mesh CreateSphere(ID3D11Device* device, float radius = 1.0f, UINT slices = 48, UINT stacks = 24);
    static Mesh CreatePlane(ID3D11Device* device, float width = 12.0f, float depth = 12.0f);
    static Mesh CreateFromData(
        ID3D11Device* device,
        const std::vector<Vertex>& vertices,
        const std::vector<UINT>& indices,
        std::vector<SubMesh> subMeshes = {},
        std::vector<ModelMaterial> materials = {}
    );

    /// メッシュ全体を一括描画する（ShadowPass 等）。
    void Draw(ID3D11DeviceContext* context) const;

    /// サブメッシュ単位の描画準備（VB/IB バインド）と個別描画。
    void BindBuffers(ID3D11DeviceContext* context) const;
    void DrawSubMesh(ID3D11DeviceContext* context, const SubMesh& subMesh) const;

    const std::vector<SubMesh>&       GetSubMeshes() const { return m_subMeshes; }
    const std::vector<ModelMaterial>& GetMaterials() const { return m_materials; }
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
    std::vector<SubMesh>                 m_subMeshes;
    std::vector<ModelMaterial>           m_materials;
};
