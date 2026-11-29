#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <cstdint>
#include <string>
#include <vector>

/// メッシュ共通の頂点レイアウト。
struct Vertex {
    DirectX::XMFLOAT3 position;
    DirectX::XMFLOAT3 normal;
    DirectX::XMFLOAT2 uv;
    DirectX::XMFLOAT4 tangent; // xyz: 接線, w: 従接線符号 (+1 / -1)
    uint32_t          boneIndices[4]{ 0, 0, 0, 0 };
    float             boneWeights[4]{ 0.0f, 0.0f, 0.0f, 0.0f };
};

/// モデル内のマテリアル単位の描画範囲。
struct SubMesh {
    UINT startIndex    = 0;
    UINT indexCount    = 0;
    UINT materialIndex = 0;
};

/// モデルのマテリアルと PBR テクスチャ SRV。
struct ModelMaterial {
    std::string       name = "Material";
    std::string       albedoDebug = "(none)";
    DirectX::XMFLOAT3 baseColor{ 1.0f, 1.0f, 1.0f };
    float             metallicFactor  = 1.0f;
    float             roughnessFactor = 1.0f;
    DirectX::XMFLOAT2 uvScale{ 1.0f, 1.0f };
    DirectX::XMFLOAT2 uvOffset{ 0.0f, 0.0f };
    int               uvChannel  = 0;
    UINT              uvSetCount = 0;
    DirectX::XMFLOAT2 uvMin{ 0.0f, 0.0f };
    DirectX::XMFLOAT2 uvMax{ 0.0f, 0.0f };

    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> albedoSrv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> normalSrv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> metallicRoughnessSrv;
};

/// 頂点バッファ・インデックスバッファ・サブメッシュを保持するメッシュ。
class Mesh {
public:
    static Mesh CreateSphere(ID3D11Device* device, float radius = 1.0f, UINT slices = 48, UINT stacks = 24);
    static Mesh CreatePlane(ID3D11Device* device, float width = 12.0f, float depth = 12.0f);
    static Mesh CreateCube(ID3D11Device* device, float size = 1.0f);
    static Mesh CreateTetrahedron(ID3D11Device* device, float radius = 0.75f);
    static Mesh CreateCapsule(ID3D11Device* device, float radius = 0.45f, float cylinderHeight = 0.8f, UINT slices = 32, UINT hemiStacks = 12);
    static Mesh CreateCylinder(ID3D11Device* device, float radius = 0.5f, float height = 1.4f, UINT slices = 32);
    static Mesh CreateCone(ID3D11Device* device, float radius = 0.6f, float height = 1.4f, UINT slices = 32);
    static Mesh CreateTorus(ID3D11Device* device, float majorRadius = 0.65f, float minorRadius = 0.25f, UINT majorSegs = 40, UINT minorSegs = 24);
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
    std::vector<ModelMaterial>&       GetMaterialsMutable() { return m_materials; }
    bool IsValid() const { return m_vertexBuffer && m_indexBuffer && m_indexCount > 0; }
    bool IsSkinned() const { return m_isSkinned; }
    void SetSkinned(bool skinned) { m_isSkinned = skinned; }
    const DirectX::XMFLOAT3& GetBoundsCenter() const { return m_boundsCenter; }
    const DirectX::XMFLOAT3& GetBoundsExtents() const { return m_boundsExtents; }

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
    bool                                 m_isSkinned  = false;
    DirectX::XMFLOAT3                    m_boundsCenter{ 0.0f, 0.0f, 0.0f };
    DirectX::XMFLOAT3                    m_boundsExtents{ 0.5f, 0.5f, 0.5f };
    std::vector<SubMesh>                 m_subMeshes;
    std::vector<ModelMaterial>           m_materials;
};
