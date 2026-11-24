#pragma once

#include <DirectXMath.h>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

/// GPU 定数バッファの最大ボーン数。
constexpr uint32_t kMaxBones = 256;

/// Assimp から抽出したモデル内ノード階層の軽量メタデータ。
struct ModelNodeInfo {
    std::string                name;
    DirectX::XMFLOAT4X4        localTransform{};
    std::vector<unsigned int>  meshIndices;
    std::vector<ModelNodeInfo> children;
};

struct BoneInfo {
    std::string         name;
    DirectX::XMFLOAT4X4 offsetMatrix{}; // Mesh空間 -> Boneローカル空間 (Inverse Bind Pose)
};

struct VecKey {
    float             time = 0.0f;
    DirectX::XMFLOAT3 value{ 0.0f, 0.0f, 0.0f };
};

struct QuatKey {
    float             time = 0.0f;
    DirectX::XMFLOAT4 value{ 0.0f, 0.0f, 0.0f, 1.0f };
};

struct AnimationChannel {
    std::string          nodeName;
    std::vector<VecKey>  positionKeys;
    std::vector<QuatKey> rotationKeys;
    std::vector<VecKey>  scaleKeys;
};

struct AnimationClip {
    std::string name;
    float       duration       = 0.0f; // ticks
    float       ticksPerSecond = 25.0f;
    std::unordered_map<std::string, AnimationChannel> channels;

    float GetDurationSeconds() const {
        const float tps = (ticksPerSecond > 1e-4f) ? ticksPerSecond : 25.0f;
        return duration / tps;
    }
};

/// モデルのスケルトン階層とボーン行列評価ロジック。
struct SkeletonData {
    std::vector<BoneInfo>                  bones;
    std::unordered_map<std::string, uint32_t> boneNameToIndex;
    DirectX::XMFLOAT4X4                    globalInverseTransform{};

    /// 指定クリップ・時刻（秒）のボーン変換行列を計算する。
    void EvaluatePose(
        const AnimationClip* clip,
        float timeSeconds,
        bool loop,
        const ModelNodeInfo& rootNode,
        std::vector<DirectX::XMFLOAT4X4>& outBoneMatrices
    ) const;
};
