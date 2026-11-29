#pragma once

#include <DirectXMath.h>
#include <array>
#include <cmath>

/// ViewProj 行列から抽出した 6 平面による視錐台（Frustum）カリング用ヘルパー。
/// 平行投影（Directional）および透視投影（Camera / Spot / Point 6 面）の両方に対応する。
struct Frustum {
    // 各平面: (nx, ny, nz, d) で内側が nx*x + ny*y + nz*z + d >= 0
    std::array<DirectX::XMFLOAT4, 6> planes{};

    static Frustum FromViewProj(const DirectX::XMMATRIX& viewProj) {
        // DirectXMath 行ベクトル規約 (clip = world * ViewProj) の各列を抽出
        const DirectX::XMMATRIX t = DirectX::XMMatrixTranspose(viewProj);
        DirectX::XMFLOAT4 c0{}, c1{}, c2{}, c3{};
        DirectX::XMStoreFloat4(&c0, t.r[0]);
        DirectX::XMStoreFloat4(&c1, t.r[1]);
        DirectX::XMStoreFloat4(&c2, t.r[2]);
        DirectX::XMStoreFloat4(&c3, t.r[3]);

        auto normalizePlane = [](float a, float b, float c, float d) -> DirectX::XMFLOAT4 {
            const float len = std::sqrt(a * a + b * b + c * c);
            if (len <= 1e-6f) {
                return { 0.0f, 0.0f, 0.0f, 1.0f };
            }
            const float inv = 1.0f / len;
            return { a * inv, b * inv, c * inv, d * inv };
        };

        Frustum f;
        // Left (x >= -w), Right (x <= w)
        f.planes[0] = normalizePlane(c3.x + c0.x, c3.y + c0.y, c3.z + c0.z, c3.w + c0.w);
        f.planes[1] = normalizePlane(c3.x - c0.x, c3.y - c0.y, c3.z - c0.z, c3.w - c0.w);
        // Bottom (y >= -w), Top (y <= w)
        f.planes[2] = normalizePlane(c3.x + c1.x, c3.y + c1.y, c3.z + c1.z, c3.w + c1.w);
        f.planes[3] = normalizePlane(c3.x - c1.x, c3.y - c1.y, c3.z - c1.z, c3.w - c1.w);
        // Near (z >= 0: DirectX NDC 深度規約), Far (z <= w)
        f.planes[4] = normalizePlane(c2.x,        c2.y,        c2.z,        c2.w);
        f.planes[5] = normalizePlane(c3.x - c2.x, c3.y - c2.y, c3.z - c2.z, c3.w - c2.w);
        return f;
    }

    bool IntersectsAABB(
        const DirectX::XMFLOAT3& localCenter,
        const DirectX::XMFLOAT3& localExtents,
        const DirectX::XMMATRIX& world
    ) const {
        using namespace DirectX;

        const XMVECTOR centerW = XMVector3TransformCoord(XMLoadFloat3(&localCenter), world);
        const XMVECTOR absR0   = XMVectorAbs(world.r[0]);
        const XMVECTOR absR1   = XMVectorAbs(world.r[1]);
        const XMVECTOR absR2   = XMVectorAbs(world.r[2]);
        const XMVECTOR extW    = XMVectorAdd(
            XMVectorAdd(XMVectorScale(absR0, localExtents.x), XMVectorScale(absR1, localExtents.y)),
            XMVectorScale(absR2, localExtents.z)
        );

        XMFLOAT3 c{}, e{};
        XMStoreFloat3(&c, centerW);
        XMStoreFloat3(&e, extW);

        for (const XMFLOAT4& p : planes) {
            const float dist = p.x * c.x + p.y * c.y + p.z * c.z + p.w;
            const float r    = std::abs(p.x) * e.x + std::abs(p.y) * e.y + std::abs(p.z) * e.z;
            if (dist + r < 0.0f) {
                return false;
            }
        }
        return true;
    }
};
