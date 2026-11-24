#include "AnimationData.h"
#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace {

XMFLOAT3 InterpolateVec3(const std::vector<VecKey>& keys, float animTimeTicks, const XMFLOAT3& fallback) {
    if (keys.empty()) {
        return fallback;
    }
    if (keys.size() == 1 || animTimeTicks <= keys.front().time) {
        return keys.front().value;
    }
    if (animTimeTicks >= keys.back().time) {
        return keys.back().value;
    }

    auto it = std::upper_bound(
        keys.begin(), keys.end(), animTimeTicks,
        [](float t, const VecKey& k) { return t < k.time; }
    );
    const size_t idx1 = static_cast<size_t>(std::distance(keys.begin(), it));
    const size_t idx0 = idx1 - 1;
    const float  dt   = keys[idx1].time - keys[idx0].time;
    const float  f    = (dt > 1e-6f) ? ((animTimeTicks - keys[idx0].time) / dt) : 0.0f;

    XMFLOAT3 res{};
    XMStoreFloat3(&res, XMVectorLerp(XMLoadFloat3(&keys[idx0].value), XMLoadFloat3(&keys[idx1].value), f));
    return res;
}

XMFLOAT4 InterpolateQuat(const std::vector<QuatKey>& keys, float animTimeTicks, const XMFLOAT4& fallback) {
    if (keys.empty()) {
        return fallback;
    }
    if (keys.size() == 1 || animTimeTicks <= keys.front().time) {
        return keys.front().value;
    }
    if (animTimeTicks >= keys.back().time) {
        return keys.back().value;
    }

    auto it = std::upper_bound(
        keys.begin(), keys.end(), animTimeTicks,
        [](float t, const QuatKey& k) { return t < k.time; }
    );
    const size_t idx1 = static_cast<size_t>(std::distance(keys.begin(), it));
    const size_t idx0 = idx1 - 1;
    const float  dt   = keys[idx1].time - keys[idx0].time;
    const float  f    = (dt > 1e-6f) ? ((animTimeTicks - keys[idx0].time) / dt) : 0.0f;

    XMVECTOR q0 = XMLoadFloat4(&keys[idx0].value);
    XMVECTOR q1 = XMLoadFloat4(&keys[idx1].value);
    // 最短経路補間のため内積が負なら反転
    if (XMVectorGetX(XMQuaternionDot(q0, q1)) < 0.0f) {
        q1 = XMVectorNegate(q1);
    }

    XMFLOAT4 res{};
    XMStoreFloat4(&res, XMQuaternionNormalize(XMQuaternionSlerp(q0, q1, f)));
    return res;
}

void EvaluateNodeRecursive(
    const SkeletonData& skel,
    const AnimationClip* clip,
    float animTimeTicks,
    const ModelNodeInfo& node,
    const XMMATRIX& parentTransform,
    const XMMATRIX& globalInverse,
    std::vector<XMFLOAT4X4>& outBoneMatrices
) {
    XMMATRIX localTransform = XMLoadFloat4x4(&node.localTransform);

    if (clip) {
        if (auto it = clip->channels.find(node.name); it != clip->channels.end()) {
            const AnimationChannel& ch = it->second;
            XMVECTOR baseS{}, baseR{}, baseT{};
            XMFLOAT3 defPos{ 0.0f, 0.0f, 0.0f };
            XMFLOAT4 defRot{ 0.0f, 0.0f, 0.0f, 1.0f };
            XMFLOAT3 defScl{ 1.0f, 1.0f, 1.0f };
            if (XMMatrixDecompose(&baseS, &baseR, &baseT, localTransform)) {
                XMStoreFloat3(&defPos, baseT);
                XMStoreFloat4(&defRot, baseR);
                XMStoreFloat3(&defScl, baseS);
            }

            const XMFLOAT3 pos = InterpolateVec3(ch.positionKeys, animTimeTicks, defPos);
            const XMFLOAT4 rot = InterpolateQuat(ch.rotationKeys, animTimeTicks, defRot);
            const XMFLOAT3 scl = InterpolateVec3(ch.scaleKeys, animTimeTicks, defScl);

            const XMMATRIX S = XMMatrixScaling(scl.x, scl.y, scl.z);
            const XMMATRIX R = XMMatrixRotationQuaternion(XMLoadFloat4(&rot));
            const XMMATRIX T = XMMatrixTranslation(pos.x, pos.y, pos.z);
            localTransform = S * R * T;
        }
    }

    // DirectXMath 行ベクトル規約: global = local * parent
    const XMMATRIX globalTransform = localTransform * parentTransform;

    if (auto bit = skel.boneNameToIndex.find(node.name); bit != skel.boneNameToIndex.end()) {
        const uint32_t boneIdx = bit->second;
        if (boneIdx < outBoneMatrices.size()) {
            const XMMATRIX offset = XMLoadFloat4x4(&skel.bones[boneIdx].offsetMatrix);
            const XMMATRIX finalMat = offset * globalTransform * globalInverse;
            XMStoreFloat4x4(&outBoneMatrices[boneIdx], finalMat);
        }
    }

    for (const auto& child : node.children) {
        EvaluateNodeRecursive(skel, clip, animTimeTicks, child, globalTransform, globalInverse, outBoneMatrices);
    }
}

} // namespace

void SkeletonData::EvaluatePose(
    const AnimationClip* clip,
    float timeSeconds,
    bool loop,
    const ModelNodeInfo& rootNode,
    std::vector<XMFLOAT4X4>& outBoneMatrices
) const {
    const size_t boneCount = (std::min)(bones.size(), static_cast<size_t>(kMaxBones));
    outBoneMatrices.resize(boneCount);
    for (size_t i = 0; i < boneCount; ++i) {
        XMStoreFloat4x4(&outBoneMatrices[i], XMMatrixIdentity());
    }
    if (boneCount == 0) {
        return;
    }

    float animTimeTicks = 0.0f;
    if (clip && clip->duration > 0.0f) {
        const float tps = (clip->ticksPerSecond > 1e-4f) ? clip->ticksPerSecond : 25.0f;
        const float rawTicks = timeSeconds * tps;
        animTimeTicks = loop ? std::fmod(rawTicks, clip->duration) : (std::min)(rawTicks, clip->duration);
        if (animTimeTicks < 0.0f) {
            animTimeTicks += clip->duration;
        }
    }

    const XMMATRIX globalInv = XMLoadFloat4x4(&globalInverseTransform);
    EvaluateNodeRecursive(*this, clip, animTimeTicks, rootNode, XMMatrixIdentity(), globalInv, outBoneMatrices);
}
