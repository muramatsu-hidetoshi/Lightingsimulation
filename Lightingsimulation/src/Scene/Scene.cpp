#include "Scene.h"
#include "../Graphics/Material.h"
#include "../Graphics/ModelLoader.h"
#include "../Graphics/RenderContext.h"
#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace {

XMFLOAT3 QuaternionToEulerDeg(const XMFLOAT4& q) {
    // Roll (Z), Pitch (X), Yaw (Y) - DirectXMath XMMatrixRotationRollPitchYaw と整合する分解
    const XMVECTOR qv = XMQuaternionNormalize(XMLoadFloat4(&q));
    const XMMATRIX m  = XMMatrixRotationQuaternion(qv);
    XMFLOAT4X4 mf{};
    XMStoreFloat4x4(&mf, m);

    const float sinPitch = std::clamp(-mf._32, -1.0f, 1.0f);
    const float pitch    = std::asin(sinPitch);
    float       yaw      = 0.0f;
    float       roll     = 0.0f;

    if (std::abs(std::cos(pitch)) > 1e-4f) {
        yaw  = std::atan2(mf._31, mf._33);
        roll = std::atan2(mf._12, mf._22);
    } else {
        yaw  = std::atan2(-mf._13, mf._11);
        roll = 0.0f;
    }

    return {
        XMConvertToDegrees(pitch),
        XMConvertToDegrees(yaw),
        XMConvertToDegrees(roll)
    };
}

XMFLOAT3 ClampSafeScale(const XMFLOAT3& s) {
    auto safeAxis = [](float v) {
        return (std::abs(v) < 1e-4f) ? (v < 0.0f ? -1e-4f : 1e-4f) : v;
    };
    return { safeAxis(s.x), safeAxis(s.y), safeAxis(s.z) };
}

} // namespace

EntityId Scene::CreateEntity(const std::string& name) {
    const EntityId id = m_nextId++;
    m_entities.push_back(id);

    TransformComponent tr{};
    XMStoreFloat4x4(&tr.localMatrix, XMMatrixIdentity());
    XMStoreFloat4x4(&tr.worldMatrix, XMMatrixIdentity());
    XMStoreFloat4x4(&tr.worldInvTranspose, XMMatrixIdentity());
    m_transforms.emplace(id, tr);

    HierarchyComponent h{};
    h.name = name;
    m_hierarchies.emplace(id, std::move(h));
    return id;
}

EntityId Scene::DuplicateEntity(EntityId sourceId) {
    if (!IsValid(sourceId)) {
        return kInvalidEntity;
    }
    const auto* srcH = GetHierarchy(sourceId);
    const EntityId parentId = srcH ? srcH->parent : kInvalidEntity;
    std::unordered_map<EntityId, EntityId> idMap;
    const EntityId copyRoot = DuplicateEntityRecursive(sourceId, parentId, idMap);
    for (const auto& [oldId, newId] : idMap) {
        if (auto* mr = GetMeshRenderer(newId); mr && mr->animatorEntity != kInvalidEntity) {
            if (auto it = idMap.find(mr->animatorEntity); it != idMap.end()) {
                mr->animatorEntity = it->second;
            }
        }
    }
    if (auto* copyH = GetHierarchy(copyRoot)) {
        copyH->name += " (Copy)";
    }
    if (auto* copyTr = GetTransform(copyRoot)) {
        XMFLOAT3 pos = copyTr->position;
        pos.x += 1.2f;
        SetPosition(copyRoot, pos);
    }
    return copyRoot;
}

EntityId Scene::DuplicateEntityRecursive(
    EntityId sourceId,
    EntityId newParent,
    std::unordered_map<EntityId, EntityId>& outIdMap
) {
    const auto* srcH = GetHierarchy(sourceId);
    if (!srcH) {
        return kInvalidEntity;
    }

    const EntityId newId = CreateEntity(srcH->name);
    outIdMap[sourceId] = newId;
    if (auto* newH = GetHierarchy(newId)) {
        newH->active = srcH->active;
    }
    SetParent(newId, newParent);

    if (const auto* srcTr = GetTransform(sourceId)) {
        SetPosition(newId, srcTr->position);
        SetRotationQuat(newId, srcTr->rotationQuat);
        SetScale(newId, srcTr->scale);
    }
    if (const auto* srcMr = GetMeshRenderer(sourceId)) {
        MeshRendererComponent mrCopy = *srcMr;
        for (auto& mat : mrCopy.materials) {
            if (mat) {
                mat = mat->Clone(mat->name);
            }
        }
        AddMeshRenderer(newId, mrCopy);
    }
    if (const auto* srcLc = GetLight(sourceId)) {
        AddLight(newId, *srcLc);
    }
    if (const auto* srcAnim = GetAnimator(sourceId)) {
        AddAnimator(newId, *srcAnim);
    }

    const auto childrenCopy = srcH->children;
    for (EntityId child : childrenCopy) {
        DuplicateEntityRecursive(child, newId, outIdMap);
    }
    return newId;
}

void Scene::DestroyEntity(EntityId id) {
    if (!IsValid(id)) {
        return;
    }

    // 子孫を先に再帰削除（リストのコピーを使う）
    if (auto* h = GetHierarchy(id)) {
        const auto childrenCopy = h->children;
        for (EntityId child : childrenCopy) {
            DestroyEntity(child);
        }
        if (h->parent != kInvalidEntity) {
            if (auto* parentH = GetHierarchy(h->parent)) {
                auto& c = parentH->children;
                c.erase(std::remove(c.begin(), c.end(), id), c.end());
            }
        }
    }

    m_transforms.erase(id);
    m_hierarchies.erase(id);
    m_renderers.erase(id);
    m_lights.erase(id);
    m_animators.erase(id);
    m_entities.erase(std::remove(m_entities.begin(), m_entities.end(), id), m_entities.end());
}

void Scene::Clear() {
    m_entities.clear();
    m_transforms.clear();
    m_hierarchies.clear();
    m_renderers.clear();
    m_lights.clear();
    m_animators.clear();
    m_nextId = 1;
}

bool Scene::IsValid(EntityId id) const {
    return id != kInvalidEntity && m_hierarchies.contains(id);
}

TransformComponent* Scene::GetTransform(EntityId id) {
    auto it = m_transforms.find(id);
    return (it != m_transforms.end()) ? &it->second : nullptr;
}

const TransformComponent* Scene::GetTransform(EntityId id) const {
    auto it = m_transforms.find(id);
    return (it != m_transforms.end()) ? &it->second : nullptr;
}

HierarchyComponent* Scene::GetHierarchy(EntityId id) {
    auto it = m_hierarchies.find(id);
    return (it != m_hierarchies.end()) ? &it->second : nullptr;
}

const HierarchyComponent* Scene::GetHierarchy(EntityId id) const {
    auto it = m_hierarchies.find(id);
    return (it != m_hierarchies.end()) ? &it->second : nullptr;
}

MeshRendererComponent& Scene::AddMeshRenderer(EntityId id, const MeshRendererComponent& comp) {
    m_renderers[id] = comp;
    return m_renderers[id];
}

MeshRendererComponent* Scene::GetMeshRenderer(EntityId id) {
    auto it = m_renderers.find(id);
    return (it != m_renderers.end()) ? &it->second : nullptr;
}

const MeshRendererComponent* Scene::GetMeshRenderer(EntityId id) const {
    auto it = m_renderers.find(id);
    return (it != m_renderers.end()) ? &it->second : nullptr;
}

LightComponent& Scene::AddLight(EntityId id, const LightComponent& comp) {
    m_lights[id] = comp;
    return m_lights[id];
}

LightComponent* Scene::GetLight(EntityId id) {
    auto it = m_lights.find(id);
    return (it != m_lights.end()) ? &it->second : nullptr;
}

const LightComponent* Scene::GetLight(EntityId id) const {
    auto it = m_lights.find(id);
    return (it != m_lights.end()) ? &it->second : nullptr;
}

AnimatorComponent& Scene::AddAnimator(EntityId id, const AnimatorComponent& comp) {
    m_animators[id] = comp;
    return m_animators[id];
}

AnimatorComponent* Scene::GetAnimator(EntityId id) {
    auto it = m_animators.find(id);
    return (it != m_animators.end()) ? &it->second : nullptr;
}

const AnimatorComponent* Scene::GetAnimator(EntityId id) const {
    auto it = m_animators.find(id);
    return (it != m_animators.end()) ? &it->second : nullptr;
}

bool Scene::SetParent(EntityId child, EntityId newParent) {
    if (!IsValid(child) || child == newParent) {
        return false;
    }
    if (newParent != kInvalidEntity && !IsValid(newParent)) {
        return false;
    }

    // 循環参照チェック
    EntityId cursor = newParent;
    while (cursor != kInvalidEntity) {
        if (cursor == child) {
            return false;
        }
        const auto* ch = GetHierarchy(cursor);
        cursor = ch ? ch->parent : kInvalidEntity;
    }

    HierarchyComponent* childH = GetHierarchy(child);
    if (childH->parent == newParent) {
        return true;
    }

    if (childH->parent != kInvalidEntity) {
        if (auto* oldParentH = GetHierarchy(childH->parent)) {
            auto& c = oldParentH->children;
            c.erase(std::remove(c.begin(), c.end(), child), c.end());
        }
    }

    childH->parent = newParent;
    if (newParent != kInvalidEntity) {
        GetHierarchy(newParent)->children.push_back(child);
    }

    MarkDirtyRecursive(child);
    return true;
}

void Scene::MarkDirtyRecursive(EntityId id) {
    if (auto* tr = GetTransform(id)) {
        tr->dirty = true;
    }
    if (const auto* h = GetHierarchy(id)) {
        for (EntityId child : h->children) {
            MarkDirtyRecursive(child);
        }
    }
}

void Scene::SetPosition(EntityId id, const XMFLOAT3& pos) {
    if (auto* tr = GetTransform(id)) {
        tr->position = pos;
        MarkDirtyRecursive(id);
    }
}

void Scene::SetRotationEulerDeg(EntityId id, const XMFLOAT3& eulerDeg) {
    if (auto* tr = GetTransform(id)) {
        tr->rotationEulerDeg = eulerDeg;
        const XMVECTOR q = XMQuaternionRotationRollPitchYaw(
            XMConvertToRadians(eulerDeg.x),
            XMConvertToRadians(eulerDeg.y),
            XMConvertToRadians(eulerDeg.z)
        );
        XMStoreFloat4(&tr->rotationQuat, XMQuaternionNormalize(q));
        MarkDirtyRecursive(id);
    }
}

void Scene::SetRotationQuat(EntityId id, const XMFLOAT4& quat) {
    if (auto* tr = GetTransform(id)) {
        const XMVECTOR q = XMQuaternionNormalize(XMLoadFloat4(&quat));
        XMStoreFloat4(&tr->rotationQuat, q);
        tr->rotationEulerDeg = QuaternionToEulerDeg(tr->rotationQuat);
        MarkDirtyRecursive(id);
    }
}

void Scene::SetScale(EntityId id, const XMFLOAT3& scale) {
    if (auto* tr = GetTransform(id)) {
        tr->scale = ClampSafeScale(scale);
        MarkDirtyRecursive(id);
    }
}

void Scene::UpdateTransforms() {
    const XMMATRIX identity = XMMatrixIdentity();
    for (EntityId id : m_entities) {
        const auto* h = GetHierarchy(id);
        if (h && h->parent == kInvalidEntity) {
            UpdateTransformRecursive(id, identity, false);
        }
    }
}

void Scene::UpdateAnimations(float deltaTime) {
    for (auto& [id, anim] : m_animators) {
        if (!IsActiveInHierarchy(id) || !anim.modelAsset || !anim.modelAsset->skeleton) {
            continue;
        }
        const auto& baseClips  = anim.modelAsset->animations;
        const size_t baseCount = baseClips.size();
        const size_t totalCount = baseCount + anim.extraClips.size();

        const AnimationClip* clip = nullptr;
        if (totalCount > 0) {
            const int32_t safeIdx = std::clamp(anim.clipIndex, 0, static_cast<int32_t>(totalCount) - 1);
            anim.clipIndex = safeIdx;
            const size_t uIdx = static_cast<size_t>(safeIdx);
            clip = (uIdx < baseCount) ? &baseClips[uIdx] : &anim.extraClips[uIdx - baseCount];

            const float durSec = clip->GetDurationSeconds();
            if (anim.playing && durSec > 1e-5f) {
                anim.currentTime += deltaTime * anim.speed;
                if (anim.loop) {
                    anim.currentTime = std::fmod(anim.currentTime, durSec);
                    if (anim.currentTime < 0.0f) {
                        anim.currentTime += durSec;
                    }
                } else if (anim.currentTime >= durSec) {
                    anim.currentTime = durSec;
                    anim.playing     = false;
                } else if (anim.currentTime < 0.0f) {
                    anim.currentTime = 0.0f;
                    anim.playing     = false;
                }
            }
        }
        anim.modelAsset->skeleton->EvaluatePose(
            anim.bindPose ? nullptr : clip,
            anim.currentTime,
            anim.loop,
            anim.modelAsset->rootNode,
            anim.boneMatrices
        );
    }
}

void Scene::UpdateTransformRecursive(EntityId id, const XMMATRIX& parentWorld, bool parentDirty) {
    TransformComponent*       tr = GetTransform(id);
    const HierarchyComponent* h  = GetHierarchy(id);
    if (!tr || !h) {
        return;
    }

    const bool needUpdate = tr->dirty || parentDirty;
    if (needUpdate) {
        const XMFLOAT3 safeS = ClampSafeScale(tr->scale);
        const XMMATRIX S = XMMatrixScaling(safeS.x, safeS.y, safeS.z);
        const XMMATRIX R = XMMatrixRotationQuaternion(XMQuaternionNormalize(XMLoadFloat4(&tr->rotationQuat)));
        const XMMATRIX T = XMMatrixTranslation(tr->position.x, tr->position.y, tr->position.z);

        // DirectXMath 行ベクトル規約: Local = Scale * Rotation * Translation
        const XMMATRIX local = S * R * T;
        const XMMATRIX world = local * parentWorld;

        XMVECTOR det{};
        XMMATRIX invWorld = XMMatrixInverse(&det, world);
        if (std::abs(XMVectorGetX(det)) < 1e-6f) {
            invWorld = XMMatrixIdentity();
        }

        XMStoreFloat4x4(&tr->localMatrix, local);
        XMStoreFloat4x4(&tr->worldMatrix, world);
        // HLSL 側が既定 column_major で転置して読むため、invWorld をそのまま渡すと InverseTranspose になる
        XMStoreFloat4x4(&tr->worldInvTranspose, invWorld);
        tr->dirty = false;
    }

    const XMMATRIX worldMat = XMLoadFloat4x4(&tr->worldMatrix);
    for (EntityId child : h->children) {
        UpdateTransformRecursive(child, worldMat, needUpdate);
    }
}

bool Scene::IsActiveInHierarchy(EntityId id) const {
    EntityId cur = id;
    while (cur != kInvalidEntity) {
        const auto* h = GetHierarchy(cur);
        if (!h || !h->active) {
            return false;
        }
        cur = h->parent;
    }
    return true;
}

void Scene::SyncLightsToContext(RenderContext& ctx) const {
    ctx.lights.clear();
    ctx.cookieSrvs.clear();
    ctx.sunShadowIndex  = -1;
    ctx.sunCascadeCount = 1;
    bool foundMainDir   = false;
    int  nextShadowSlot = 0;

    for (EntityId id : m_entities) {
        if (!IsActiveInHierarchy(id)) {
            continue;
        }
        const auto* lc = GetLight(id);
        const auto* tr = GetTransform(id);
        if (!lc || !tr) {
            continue;
        }

        const XMMATRIX world   = XMLoadFloat4x4(&tr->worldMatrix);
        const XMVECTOR rightV  = XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(1.0f, 0.0f, 0.0f, 0.0f), world));
        const XMVECTOR upV     = XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f), world));
        const XMVECTOR forward = XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f), world));

        LightData ld{};
        ld.type         = static_cast<uint32_t>(lc->type);
        ld.position     = { tr->worldMatrix._41, tr->worldMatrix._42, tr->worldMatrix._43 };
        XMStoreFloat3(&ld.direction, forward);
        XMStoreFloat3(&ld.right, rightV);
        XMStoreFloat3(&ld.up, upV);
        ld.range        = lc->range;
        ld.color        = lc->color;
        ld.intensity    = lc->intensity;
        ld.innerCos     = std::cos(XMConvertToRadians(lc->innerDeg));
        ld.outerCos     = std::cos(XMConvertToRadians((std::max)(lc->outerDeg, lc->innerDeg + 0.5f)));

        const bool isMainSunCandidate = (!foundMainDir && lc->type == LightType::Directional && lc->shadowIndex >= 0);
        const bool isOmniShadow =
            (lc->type == LightType::Point || lc->type == LightType::AreaSphere);
        const bool supportsShadow =
            (isOmniShadow || lc->type == LightType::Directional || lc->type == LightType::Spot ||
             lc->type == LightType::Projector || lc->type == LightType::IES ||
             lc->type == LightType::AreaRect  || lc->type == LightType::AreaDisk);
        int neededSlices = isOmniShadow ? 6 : 1;
        if (isMainSunCandidate && ctx.csmEnabled &&
            nextShadowSlot + RenderContext::kCsmCascadeCount <= static_cast<int>(RenderContext::kMaxShadowMaps)) {
            neededSlices = RenderContext::kCsmCascadeCount;
        }
        if (lc->shadowIndex >= 0 && supportsShadow &&
            nextShadowSlot + neededSlices <= static_cast<int>(RenderContext::kMaxShadowMaps)) {
            ld.shadowIndex = nextShadowSlot;
            nextShadowSlot += neededSlices;
        } else {
            ld.shadowIndex = -1;
        }
        ld.lightingMask = lc->lightingMask;
        ld.sizeX        = lc->areaSize.x;
        ld.sizeY        = lc->areaSize.y;
        ld.secondaryColor = lc->secondaryColor;

        ld.cookieIndex = -1;
        if (lc->type == LightType::Projector || lc->type == LightType::IES ||
            lc->type == LightType::AreaRect  || lc->type == LightType::AreaDisk) {
            if (lc->cookieMode == 0 && lc->cookieSrv) {
                if (ctx.cookieSrvs.size() < RenderContext::kMaxCookieTextures) {
                    ld.cookieIndex = static_cast<int32_t>(ctx.cookieSrvs.size());
                    ctx.cookieSrvs.push_back(lc->cookieSrv.Get());
                } else {
                    ld.cookieIndex = -2;
                }
            } else if (lc->cookieMode <= -2 && lc->cookieMode >= -4) {
                ld.cookieIndex = lc->cookieMode;
            } else if (lc->type == LightType::Projector || lc->type == LightType::IES) {
                ld.cookieIndex = -2;
            }
        }

        if (!foundMainDir && lc->type == LightType::Directional && ld.shadowIndex >= 0) {
            ctx.lightDir        = ld.direction;
            ctx.sunShadowIndex  = ld.shadowIndex;
            ctx.sunCascadeCount = neededSlices;
            foundMainDir        = true;
        }
        ctx.lights.push_back(ld);
    }
}
