#include "Mesh.h"

#include <cmath>
#include <vector>

using namespace DirectX;

namespace {

void AddFlatTriangle(
    std::vector<Vertex>& vertices,
    std::vector<UINT>& indices,
    const XMFLOAT3& p0,
    const XMFLOAT3& p1,
    const XMFLOAT3& p2,
    const XMFLOAT2& uv0,
    const XMFLOAT2& uv1,
    const XMFLOAT2& uv2
) {
    const XMVECTOR v0 = XMLoadFloat3(&p0);
    const XMVECTOR v1 = XMLoadFloat3(&p1);
    const XMVECTOR v2 = XMLoadFloat3(&p2);
    const XMVECTOR e1 = XMVectorSubtract(v1, v0);
    const XMVECTOR e2 = XMVectorSubtract(v2, v0);

    XMFLOAT3 normal{};
    XMStoreFloat3(&normal, XMVector3Normalize(XMVector3Cross(e1, e2)));

    XMFLOAT3 tangent{};
    const float du1 = uv1.x - uv0.x;
    const float dv1 = uv1.y - uv0.y;
    const float du2 = uv2.x - uv0.x;
    const float dv2 = uv2.y - uv0.y;
    const float det = du1 * dv2 - du2 * dv1;
    if (std::abs(det) > 1e-6f) {
        const float invDet = 1.0f / det;
        const XMVECTOR tVec = XMVectorScale(
            XMVectorSubtract(XMVectorScale(e1, dv2), XMVectorScale(e2, dv1)),
            invDet
        );
        XMStoreFloat3(&tangent, XMVector3Normalize(tVec));
    } else {
        XMStoreFloat3(&tangent, XMVector3Normalize(e1));
    }

    const UINT base = static_cast<UINT>(vertices.size());
    vertices.push_back({ p0, normal, uv0, { tangent.x, tangent.y, tangent.z, 1.0f } });
    vertices.push_back({ p1, normal, uv1, { tangent.x, tangent.y, tangent.z, 1.0f } });
    vertices.push_back({ p2, normal, uv2, { tangent.x, tangent.y, tangent.z, 1.0f } });
    indices.push_back(base + 0);
    indices.push_back(base + 1);
    indices.push_back(base + 2);
}

void AddFlatQuad(
    std::vector<Vertex>& vertices,
    std::vector<UINT>& indices,
    const XMFLOAT3& p0,
    const XMFLOAT3& p1,
    const XMFLOAT3& p2,
    const XMFLOAT3& p3
) {
    AddFlatTriangle(vertices, indices, p0, p1, p2, { 0.0f, 1.0f }, { 0.0f, 0.0f }, { 1.0f, 0.0f });
    AddFlatTriangle(vertices, indices, p0, p2, p3, { 0.0f, 1.0f }, { 1.0f, 0.0f }, { 1.0f, 1.0f });
}

void BuildRingGridIndices(std::vector<UINT>& indices, UINT stacks, UINT slices) {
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
}

} // namespace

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

    // 頂点座標からローカル AABB (center / extents) を算出
    XMFLOAT3 minP = vertices[0].position;
    XMFLOAT3 maxP = vertices[0].position;
    for (UINT i = 1; i < vertexCount; ++i) {
        const XMFLOAT3& p = vertices[i].position;
        if (p.x < minP.x) minP.x = p.x;
        if (p.y < minP.y) minP.y = p.y;
        if (p.z < minP.z) minP.z = p.z;
        if (p.x > maxP.x) maxP.x = p.x;
        if (p.y > maxP.y) maxP.y = p.y;
        if (p.z > maxP.z) maxP.z = p.z;
    }
    m_boundsCenter  = { (minP.x + maxP.x) * 0.5f, (minP.y + maxP.y) * 0.5f, (minP.z + maxP.z) * 0.5f };
    m_boundsExtents = { (maxP.x - minP.x) * 0.5f, (maxP.y - minP.y) * 0.5f, (maxP.z - minP.z) * 0.5f };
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

Mesh Mesh::CreateCube(ID3D11Device* device, float size) {
    const float h = size * 0.5f;
    std::vector<Vertex> vertices;
    std::vector<UINT>   indices;
    vertices.reserve(36);
    indices.reserve(36);

    AddFlatQuad(vertices, indices, { -h, -h, -h }, { -h,  h, -h }, {  h,  h, -h }, {  h, -h, -h }); // Front (-Z)
    AddFlatQuad(vertices, indices, {  h, -h,  h }, {  h,  h,  h }, { -h,  h,  h }, { -h, -h,  h }); // Back (+Z)
    AddFlatQuad(vertices, indices, { -h, -h,  h }, { -h,  h,  h }, { -h,  h, -h }, { -h, -h, -h }); // Left (-X)
    AddFlatQuad(vertices, indices, {  h, -h, -h }, {  h,  h, -h }, {  h,  h,  h }, {  h, -h,  h }); // Right (+X)
    AddFlatQuad(vertices, indices, { -h,  h, -h }, { -h,  h,  h }, {  h,  h,  h }, {  h,  h, -h }); // Top (+Y)
    AddFlatQuad(vertices, indices, { -h, -h,  h }, { -h, -h, -h }, {  h, -h, -h }, {  h, -h,  h }); // Bottom (-Y)

    return CreateFromData(device, vertices, indices);
}

Mesh Mesh::CreateTetrahedron(ID3D11Device* device, float radius) {
    const float topY   = radius;
    const float baseY  = -radius * 0.35f;
    const float baseR  = radius * 0.94f;
    const XMFLOAT3 top{ 0.0f, topY, 0.0f };

    XMFLOAT3 b[3]{};
    for (int i = 0; i < 3; ++i) {
        const float a = static_cast<float>(i) * (XM_2PI / 3.0f);
        b[i] = { baseR * std::cos(a), baseY, baseR * std::sin(a) };
    }

    std::vector<Vertex> vertices;
    std::vector<UINT>   indices;
    vertices.reserve(12);
    indices.reserve(12);

    // 側面 3 枚 + 底面 1 枚（外積が外向きになる頂点順）
    AddFlatTriangle(vertices, indices, top, b[1], b[0], { 0.5f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f });
    AddFlatTriangle(vertices, indices, top, b[2], b[1], { 0.5f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f });
    AddFlatTriangle(vertices, indices, top, b[0], b[2], { 0.5f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f });
    AddFlatTriangle(vertices, indices, b[0], b[1], b[2], { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 0.5f, 1.0f });

    return CreateFromData(device, vertices, indices);
}

Mesh Mesh::CreateCapsule(ID3D11Device* device, float radius, float cylinderHeight, UINT slices, UINT hemiStacks) {
    std::vector<Vertex> vertices;
    std::vector<UINT>   indices;
    const float halfH       = cylinderHeight * 0.5f;
    const UINT  totalRings  = hemiStacks * 2 + 2;

    auto pushRing = [&](float phi, float yOffset, float vCoord) {
        const float sinP = std::sin(phi);
        const float cosP = std::cos(phi);
        for (UINT slice = 0; slice <= slices; ++slice) {
            const float u     = static_cast<float>(slice) / static_cast<float>(slices);
            const float theta = u * XM_2PI;
            const float nx    = sinP * std::cos(theta);
            const float ny    = cosP;
            const float nz    = sinP * std::sin(theta);

            Vertex vert{};
            vert.position = { radius * nx, radius * ny + yOffset, radius * nz };
            vert.normal   = { nx, ny, nz };
            vert.uv       = { u, vCoord };
            vert.tangent  = { -std::sin(theta), 0.0f, std::cos(theta), 1.0f };
            vertices.push_back(vert);
        }
    };

    for (UINT s = 0; s <= hemiStacks; ++s) {
        const float t = static_cast<float>(s) / static_cast<float>(hemiStacks);
        pushRing(t * XM_PIDIV2, halfH, t * 0.35f);
    }
    for (UINT s = 0; s <= hemiStacks; ++s) {
        const float t = static_cast<float>(s) / static_cast<float>(hemiStacks);
        pushRing(XM_PIDIV2 + t * XM_PIDIV2, -halfH, 0.65f + t * 0.35f);
    }

    BuildRingGridIndices(indices, totalRings - 1, slices);
    return CreateFromData(device, vertices, indices);
}

Mesh Mesh::CreateCylinder(ID3D11Device* device, float radius, float height, UINT slices) {
    std::vector<Vertex> vertices;
    std::vector<UINT>   indices;
    const float halfH = height * 0.5f;

    // 側面リング（上・下）
    for (int r = 0; r < 2; ++r) {
        const float y = (r == 0) ? halfH : -halfH;
        const float v = (r == 0) ? 0.0f : 1.0f;
        for (UINT slice = 0; slice <= slices; ++slice) {
            const float u     = static_cast<float>(slice) / static_cast<float>(slices);
            const float theta = u * XM_2PI;
            const float nx    = std::cos(theta);
            const float nz    = std::sin(theta);
            vertices.push_back({ { radius * nx, y, radius * nz }, { nx, 0.0f, nz }, { u, v }, { -nz, 0.0f, nx, 1.0f } });
        }
    }
    BuildRingGridIndices(indices, 1, slices);

    // 上蓋 (+Y) と下蓋 (-Y)
    auto addCap = [&](float y, float ny, bool flipWinding) {
        const UINT centerIdx = static_cast<UINT>(vertices.size());
        vertices.push_back({ { 0.0f, y, 0.0f }, { 0.0f, ny, 0.0f }, { 0.5f, 0.5f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
        const UINT ringStart = static_cast<UINT>(vertices.size());
        for (UINT slice = 0; slice <= slices; ++slice) {
            const float theta = (static_cast<float>(slice) / static_cast<float>(slices)) * XM_2PI;
            const float cx = std::cos(theta);
            const float sz = std::sin(theta);
            vertices.push_back({ { radius * cx, y, radius * sz }, { 0.0f, ny, 0.0f }, { cx * 0.5f + 0.5f, sz * 0.5f + 0.5f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
        }
        for (UINT slice = 0; slice < slices; ++slice) {
            indices.push_back(centerIdx);
            if (flipWinding) {
                indices.push_back(ringStart + slice + 1);
                indices.push_back(ringStart + slice);
            } else {
                indices.push_back(ringStart + slice);
                indices.push_back(ringStart + slice + 1);
            }
        }
    };

    addCap(halfH, 1.0f, true);
    addCap(-halfH, -1.0f, false);
    return CreateFromData(device, vertices, indices);
}

Mesh Mesh::CreateCone(ID3D11Device* device, float radius, float height, UINT slices) {
    std::vector<Vertex> vertices;
    std::vector<UINT>   indices;
    const float halfH  = height * 0.5f;
    const float slopeY = radius / (height > 1e-4f ? height : 1.0f);

    // 側面（先端もスライスごとに法線を持たせる）
    for (UINT slice = 0; slice < slices; ++slice) {
        const float u0 = static_cast<float>(slice) / static_cast<float>(slices);
        const float u1 = static_cast<float>(slice + 1) / static_cast<float>(slices);
        const float t0 = u0 * XM_2PI;
        const float t1 = u1 * XM_2PI;
        const float tm = 0.5f * (t0 + t1);

        auto makeSlopeNormal = [&](float th) -> XMFLOAT3 {
            XMFLOAT3 n{};
            XMStoreFloat3(&n, XMVector3Normalize(XMVectorSet(std::cos(th), slopeY, std::sin(th), 0.0f)));
            return n;
        };

        const UINT base = static_cast<UINT>(vertices.size());
        vertices.push_back({ { 0.0f, halfH, 0.0f }, makeSlopeNormal(tm), { 0.5f * (u0 + u1), 0.0f }, { -std::sin(tm), 0.0f, std::cos(tm), 1.0f } });
        vertices.push_back({ { radius * std::cos(t1), -halfH, radius * std::sin(t1) }, makeSlopeNormal(t1), { u1, 1.0f }, { -std::sin(t1), 0.0f, std::cos(t1), 1.0f } });
        vertices.push_back({ { radius * std::cos(t0), -halfH, radius * std::sin(t0) }, makeSlopeNormal(t0), { u0, 1.0f }, { -std::sin(t0), 0.0f, std::cos(t0), 1.0f } });
        indices.push_back(base + 0);
        indices.push_back(base + 1);
        indices.push_back(base + 2);
    }

    // 底蓋 (-Y)
    const UINT centerIdx = static_cast<UINT>(vertices.size());
    vertices.push_back({ { 0.0f, -halfH, 0.0f }, { 0.0f, -1.0f, 0.0f }, { 0.5f, 0.5f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
    const UINT ringStart = static_cast<UINT>(vertices.size());
    for (UINT slice = 0; slice <= slices; ++slice) {
        const float th = (static_cast<float>(slice) / static_cast<float>(slices)) * XM_2PI;
        vertices.push_back({ { radius * std::cos(th), -halfH, radius * std::sin(th) }, { 0.0f, -1.0f, 0.0f }, { std::cos(th) * 0.5f + 0.5f, std::sin(th) * 0.5f + 0.5f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
    }
    for (UINT slice = 0; slice < slices; ++slice) {
        indices.push_back(centerIdx);
        indices.push_back(ringStart + slice);
        indices.push_back(ringStart + slice + 1);
    }

    return CreateFromData(device, vertices, indices);
}

Mesh Mesh::CreateTorus(ID3D11Device* device, float majorRadius, float minorRadius, UINT majorSegs, UINT minorSegs) {
    std::vector<Vertex> vertices;
    std::vector<UINT>   indices;
    vertices.reserve((majorSegs + 1) * (minorSegs + 1));

    for (UINT i = 0; i <= majorSegs; ++i) {
        const float u     = static_cast<float>(i) / static_cast<float>(majorSegs);
        const float theta = u * XM_2PI;
        const float cosT  = std::cos(theta);
        const float sinT  = std::sin(theta);

        for (UINT j = 0; j <= minorSegs; ++j) {
            const float v    = static_cast<float>(j) / static_cast<float>(minorSegs);
            const float phi  = v * XM_2PI;
            const float cosP = std::cos(phi);
            const float sinP = std::sin(phi);

            const float nx = cosP * cosT;
            const float ny = sinP;
            const float nz = cosP * sinT;

            const float r = majorRadius + minorRadius * cosP;
            Vertex vert{};
            vert.position = { r * cosT, minorRadius * sinP, r * sinT };
            vert.normal   = { nx, ny, nz };
            vert.uv       = { u * 2.0f, v };
            vert.tangent  = { -sinT, 0.0f, cosT, 1.0f };
            vertices.push_back(vert);
        }
    }

    BuildRingGridIndices(indices, majorSegs, minorSegs);
    return CreateFromData(device, vertices, indices);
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
