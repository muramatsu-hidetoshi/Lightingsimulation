#pragma once

#include <DirectXMath.h>
#include <cstdint>
#include <string>
#include <vector>
#include "../Graphics/LightData.h"

class Mesh;

using EntityId = uint32_t;
constexpr EntityId kInvalidEntity = 0;

/// 位置・回転 (Quaternion + UI用Euler)・スケールと計算済み行列を保持するコンポーネント。
struct TransformComponent {
    DirectX::XMFLOAT3 position{ 0.0f, 0.0f, 0.0f };
    DirectX::XMFLOAT4 rotationQuat{ 0.0f, 0.0f, 0.0f, 1.0f };
    DirectX::XMFLOAT3 rotationEulerDeg{ 0.0f, 0.0f, 0.0f };
    DirectX::XMFLOAT3 scale{ 1.0f, 1.0f, 1.0f };

    DirectX::XMFLOAT4X4 localMatrix{};
    DirectX::XMFLOAT4X4 worldMatrix{};
    DirectX::XMFLOAT4X4 worldInvTranspose{};
    bool                dirty = true;
};

/// エンティティ名・有効状態・親子関係を保持するコンポーネント。
struct HierarchyComponent {
    std::string           name = "Entity";
    bool                  active = true;
    EntityId              parent = kInvalidEntity;
    std::vector<EntityId> children;
};

/// メッシュ描画と G-Buffer マテリアル設定を保持するコンポーネント。
struct MeshRendererComponent {
    const Mesh*       mesh             = nullptr;
    DirectX::XMFLOAT3 albedo{ 0.85f, 0.25f, 0.20f };
    float             metallic         = 0.1f;
    float             roughness        = 0.35f;
    uint32_t          materialId       = 1;
    uint32_t          lightingId       = 1;
    uint32_t          outlineMask      = 1;
    bool              useChecker       = false;
    bool              useTextures      = true;
    bool              overrideMaterial = false;
    bool              castShadow       = true;
};

/// ライト固有のパラメータを保持するコンポーネント（位置・向きは TransformComponent から取得）。
struct LightComponent {
    LightType         type = LightType::Point;
    DirectX::XMFLOAT3 color{ 1.0f, 1.0f, 1.0f };
    float             intensity    = 2.5f;
    float             range        = 10.0f;
    float             innerDeg     = 18.0f;
    float             outerDeg     = 32.0f;
    int32_t           shadowIndex  = -1;
    uint32_t          lightingMask = 0;
};
