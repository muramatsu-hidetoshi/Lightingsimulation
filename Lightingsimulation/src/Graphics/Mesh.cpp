#include "Mesh.h"

#include <cmath>
#include <vector>

using namespace DirectX;

bool Mesh::CreateBuffers(
    ID3D11Device* device,
    const Vertex* vertices,
    UINT vertexCount,
    const UINT* indices,
    UINT indexCount
) {
    if (!device || !vertices || !indices || vertexCount == 0 || indexCount == 0) {
        return false;
    }

    D3D11_BUFFER_DESC vbDesc{};
    vbDesc.ByteWidth = sizeof(Vertex) * vertexCount;
    vbDesc.Usage     = D3D11_USAGE_IMMUTABLE;
    vbDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;

    D3D11_SUBRESOURCE_DATA vbData{};
    vbData.pSysMem = vertices;
    if (FAILED(device->CreateBuffer(&vbDesc, &vbData, &m_vertexBuffer))) {
        return false;
    }

    D3D11_BUFFER_DESC ibDesc{};
    ibDesc.ByteWidth = sizeof(UINT) * indexCount;
    ibDesc.Usage     = D3D11_USAGE_IMMUTABLE;
    ibDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;

    D3D11_SUBRESOURCE_DATA ibData{};
    ibData.pSysMem = indices;
    if (FAILED(device->CreateBuffer(&ibDesc, &ibData, &m_indexBuffer))) {
        m_vertexBuffer.Reset();
        return false;
    }

    m_indexCount = indexCount;
    return true;
}

Mesh Mesh::CreateSphere(ID3D11Device* device, float radius, UINT slices, UINT stacks) {
    std::vector<Vertex> vertices;
    std::vector<UINT>   indices;

    vertices.reserve((stacks + 1) * (slices + 1));
    indices.reserve(stacks * slices * 6);

    for (UINT stack = 0; stack <= stacks; ++stack) {
        const float v   = static_cast<float>(stack) / static_cast<float>(stacks);
        const float phi = v * XM_PI;

        for (UINT slice = 0; slice <= slices; ++slice) {
            const float u     = static_cast<float>(slice) / static_cast<float>(slices);
            const float theta = u * XM_2PI;

            const float nx = std::sin(phi) * std::cos(theta);
            const float ny = std::cos(phi);
            const float nz = std::sin(phi) * std::sin(theta);

            Vertex vert{};
            vert.position = { radius * nx, radius * ny, radius * nz };
            vert.normal   = { nx, ny, nz };
            vert.uv       = { u, v };
            vert.tangent  = { -std::sin(theta), 0.0f, std::cos(theta), 1.0f };
            vertices.push_back(vert);
        }
    }

    const UINT stride = slices + 1;
    for (UINT stack = 0; stack < stacks; ++stack) {
        for (UINT slice = 0; slice < slices; ++slice) {
            const UINT a = stack * stride + slice;
            const UINT b = a + 1;
            const UINT c = (stack + 1) * stride + slice;
            const UINT d = c + 1;

            indices.push_back(a);
            indices.push_back(b);
            indices.push_back(c);

            indices.push_back(b);
            indices.push_back(d);
            indices.push_back(c);
        }
    }

    Mesh mesh;
    mesh.CreateBuffers(
        device,
        vertices.data(),
        static_cast<UINT>(vertices.size()),
        indices.data(),
        static_cast<UINT>(indices.size())
    );
    return mesh;
}

Mesh Mesh::CreatePlane(ID3D11Device* device, float width, float depth) {
    const float hx = width * 0.5f;
    const float hz = depth * 0.5f;

    const Vertex vertices[4] = {
        { { -hx, 0.0f,  hz }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } },
        { {  hx, 0.0f,  hz }, { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } },
        { { -hx, 0.0f, -hz }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } },
        { {  hx, 0.0f, -hz }, { 0.0f, 1.0f, 0.0f }, { 1.0f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } },
    };

    const UINT indices[6] = {
        0, 1, 3,
        0, 3, 2,
    };

    Mesh mesh;
    mesh.CreateBuffers(device, vertices, 4, indices, 6);
    return mesh;
}

Mesh Mesh::CreateFromData(
    ID3D11Device* device,
    const std::vector<Vertex>& vertices,
    const std::vector<UINT>& indices,
    std::vector<SubMesh> subMeshes,
    std::vector<ModelMaterial> materials
) {
    Mesh mesh;
    if (!vertices.empty() && !indices.empty()) {
        if (mesh.CreateBuffers(
            device,
            vertices.data(),
            static_cast<UINT>(vertices.size()),
            indices.data(),
            static_cast<UINT>(indices.size())
        )) {
            mesh.m_subMeshes = std::move(subMeshes);
            mesh.m_materials = std::move(materials);
        }
    }
    return mesh;
}

void Mesh::BindBuffers(ID3D11DeviceContext* context) const {
    if (!context || !IsValid()) {
        return;
    }

    constexpr UINT stride = sizeof(Vertex);
    constexpr UINT offset = 0;
    ID3D11Buffer* vb = m_vertexBuffer.Get();
    context->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    context->IASetIndexBuffer(m_indexBuffer.Get(), DXGI_FORMAT_R32_UINT, 0);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}

void Mesh::DrawSubMesh(ID3D11DeviceContext* context, const SubMesh& subMesh) const {
    if (!context || !IsValid() || subMesh.indexCount == 0) {
        return;
    }
    context->DrawIndexed(subMesh.indexCount, subMesh.startIndex, 0);
}

void Mesh::Draw(ID3D11DeviceContext* context) const {
    if (!context || !IsValid()) {
        return;
    }
    BindBuffers(context);
    context->DrawIndexed(m_indexCount, 0, 0);
}
