#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
#include "AnimationData.h"
#include "Mesh.h"
#include "../Scene/Components.h"

class Scene;

/// モデルメッシュごとのローカルバウンディングボックス。
struct MeshLocalBounds {
    DirectX::XMFLOAT3 minPos{ 0.0f, 0.0f, 0.0f };
    DirectX::XMFLOAT3 maxPos{ 0.0f, 0.0f, 0.0f };
    bool              valid = false;
};

/// Assimp から読み込んだモデル内のメッシュ群・スケルトン・アニメーションを所有するアセット。
struct ModelAsset {
    std::string                    guid;
    std::filesystem::path          sourcePath;
    std::vector<Mesh>              meshes;
    std::vector<MeshLocalBounds>   meshBounds;
    ModelNodeInfo                  rootNode;
    std::shared_ptr<SkeletonData>  skeleton;
    std::vector<AnimationClip>     animations;

    void Clear() {
        meshes.clear();
        meshBounds.clear();
        skeleton.reset();
        animations.clear();
    }
    bool IsValid() const { return !meshes.empty(); }
    bool HasAnimations() const { return skeleton && !skeleton->bones.empty() && !animations.empty(); }
};

/// Assimp を用いて 3D モデル (FBX / glTF / OBJ / COLLADA) のノード階層と PBR テクスチャを読み込むローダー。
class ModelLoader {
public:
    /// モデルファイルからアセットデータのみを読み込む（階層生成は行わない）。
    static bool LoadAssetOnly(
        ID3D11Device* device,
        ID3D11DeviceContext* context,
        const std::filesystem::path& filePath,
        std::shared_ptr<ModelAsset>& outAsset,
        std::string& outError
    );

    /// 読み込み済み ModelAsset を Scene 内に階層展開して配置する。
    static bool InstantiateAsset(
        const std::shared_ptr<ModelAsset>& asset,
        Scene& scene,
        EntityId& outRootEntity
    );

    /// 読み込みと階層配置を一括で行う。
    static bool LoadHierarchy(
        ID3D11Device* device,
        ID3D11DeviceContext* context,
        const std::filesystem::path& filePath,
        Scene& scene,
        EntityId& outRootEntity,
        std::string& outError
    );

    static Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> LoadTextureFile(
        ID3D11Device* device,
        ID3D11DeviceContext* context,
        const std::filesystem::path& filePath,
        bool srgb
    );

    /// モーション専用ファイル（メッシュ無し FBX 等）からアニメーションクリップのみを読み込む。
    static bool LoadAnimationClips(
        const std::filesystem::path& filePath,
        std::vector<AnimationClip>& outClips,
        std::string& outError
    );
};
