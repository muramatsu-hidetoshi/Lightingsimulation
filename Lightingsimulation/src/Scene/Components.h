#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "../Graphics/AnimationData.h"
#include "../Graphics/LightData.h"

class Mesh;
struct ModelAsset;
struct Material;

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

/// メッシュの発生源種別（JSON シリアライズでの復元用）。
enum class MeshSourceType : uint32_t {
    None        = 0,
    Sphere      = 1,
    Plane       = 2,
    ModelMesh   = 3,
    Cube        = 4,
    Tetrahedron = 5,
    Capsule     = 6,
    Cylinder    = 7,
    Cone        = 8,
    Torus       = 9,
};

/// メッシュ描画と G-Buffer マテリアル設定を保持するコンポーネント。
struct MeshRendererComponent {
    const Mesh*                                      mesh             = nullptr;
    MeshSourceType                                   meshSource       = MeshSourceType::None;
    std::string                                      modelGuid;
    int32_t                                          modelMeshIndex   = -1;
    std::shared_ptr<ModelAsset>                      modelAsset;      // アセット寿命の共有所有
    EntityId                                         animatorEntity   = kInvalidEntity; // スキニング時の参照先 Animator
    std::vector<std::shared_ptr<Material>>           materials;       // スロット別マテリアル（共有 / Make Unique 対応）
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> overrideAlbedoSrv; // ノード個別の上書きテクスチャ
    std::string                                      overrideAlbedoGuid;
    DirectX::XMFLOAT3                                albedo{ 0.85f, 0.25f, 0.20f };
    float                                            metallic         = 0.1f;
    float                                            roughness        = 0.35f;
    uint32_t                                         materialId       = 1;
    uint32_t                                         lightingId       = 1;
    uint32_t                                         outlineMask      = 1;
    bool                                             useChecker       = false;
    bool                                             useTextures      = true;
    bool                                             castShadow       = true;
};

/// スキンメッシュのアニメーション再生状態と計算済みボーン行列を保持するコンポーネント。
struct AnimatorComponent {
    std::shared_ptr<ModelAsset>       modelAsset;
    std::vector<std::string>          extraAnimGuids;
    std::vector<AnimationClip>        extraClips;
    int32_t                           clipIndex   = 0;
    float                             currentTime = 0.0f; // 秒
    float                             speed       = 1.0f;
    bool                              playing     = true;
    bool                              loop        = true;
    bool                              bindPose    = false;
    std::vector<DirectX::XMFLOAT4X4>  boneMatrices;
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

    // 拡張ライト用パラメータ
    DirectX::XMFLOAT2 areaSize{ 2.0f, 1.2f };              // Area: (幅, 高さ) / Tube: (長さ, 半径)
    DirectX::XMFLOAT3 secondaryColor{ 0.22f, 0.18f, 0.15f }; // Hemisphere: 地面色
    int32_t           cookieMode = -2;                     // Projector: -2=WindowGrid, -3=StainedGlass, -4=CircleGobo, 0=CustomTex
    std::string       cookieTexGuid;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> cookieSrv;
};
