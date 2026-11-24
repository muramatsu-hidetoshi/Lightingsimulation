#pragma once

#include "Components.h"
#include <unordered_map>
#include <vector>

struct RenderContext;

/// ID ベースでエンティティと各コンポーネントを管理する軽量シーン (ミニ ECS)。
class Scene {
public:
    EntityId CreateEntity(const std::string& name);
    EntityId DuplicateEntity(EntityId sourceId);
    void     DestroyEntity(EntityId id);
    void     Clear();

    bool IsValid(EntityId id) const;

    TransformComponent*       GetTransform(EntityId id);
    const TransformComponent* GetTransform(EntityId id) const;

    HierarchyComponent*       GetHierarchy(EntityId id);
    const HierarchyComponent* GetHierarchy(EntityId id) const;

    MeshRendererComponent&    AddMeshRenderer(EntityId id, const MeshRendererComponent& comp);
    MeshRendererComponent*    GetMeshRenderer(EntityId id);
    const MeshRendererComponent* GetMeshRenderer(EntityId id) const;

    LightComponent&           AddLight(EntityId id, const LightComponent& comp);
    LightComponent*           GetLight(EntityId id);
    const LightComponent*     GetLight(EntityId id) const;

    AnimatorComponent&        AddAnimator(EntityId id, const AnimatorComponent& comp);
    AnimatorComponent*        GetAnimator(EntityId id);
    const AnimatorComponent*  GetAnimator(EntityId id) const;

    /// 親子関係を設定する（循環参照を防止し、子孫に dirty を伝播させる）。
    bool SetParent(EntityId child, EntityId newParent);

    /// Transform 編集ヘルパー（Euler <-> Quaternion 同期と dirty 伝播を含む）。
    void MarkDirtyRecursive(EntityId id);
    void SetPosition(EntityId id, const DirectX::XMFLOAT3& pos);
    void SetRotationEulerDeg(EntityId id, const DirectX::XMFLOAT3& eulerDeg);
    void SetRotationQuat(EntityId id, const DirectX::XMFLOAT4& quat);
    void SetScale(EntityId id, const DirectX::XMFLOAT3& scale);

    /// 親から子へ WorldMatrix と WorldInvTranspose を更新する。
    void UpdateTransforms();

    /// アクティブな AnimatorComponent の時間を進めてボーン行列を更新する。
    void UpdateAnimations(float deltaTime);

    /// LightComponent を持つアクティブなエンティティを RenderContext::lights へ同期する。
    void SyncLightsToContext(RenderContext& ctx) const;

    const std::vector<EntityId>& GetEntities() const { return m_entities; }
    bool IsActiveInHierarchy(EntityId id) const;

private:
    EntityId DuplicateEntityRecursive(
        EntityId sourceId,
        EntityId newParent,
        std::unordered_map<EntityId, EntityId>& outIdMap
    );
    void     UpdateTransformRecursive(EntityId id, const DirectX::XMMATRIX& parentWorld, bool parentDirty);

    EntityId                                      m_nextId = 1;
    std::vector<EntityId>                         m_entities;
    std::unordered_map<EntityId, TransformComponent>    m_transforms;
    std::unordered_map<EntityId, HierarchyComponent>    m_hierarchies;
    std::unordered_map<EntityId, MeshRendererComponent> m_renderers;
    std::unordered_map<EntityId, LightComponent>        m_lights;
    std::unordered_map<EntityId, AnimatorComponent>     m_animators;
};
