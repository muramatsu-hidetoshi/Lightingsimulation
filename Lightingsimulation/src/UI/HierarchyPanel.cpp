#include "HierarchyPanel.h"
#include "../Core/AssetDatabase.h"
#include "../Scene/Scene.h"
#include "../Graphics/ModelLoader.h"
#include <commdlg.h>
#include <filesystem>

using namespace DirectX;

void HierarchyPanel::Draw(Scene& scene, EditorState& state) {
    if (!state.showHierarchy) {
        return;
    }

    ImGui::Begin("Scene Hierarchy", &state.showHierarchy);

    // 追加ツールバー
    if (ImGui::Button("+ Model...")) {
        wchar_t fileBuf[MAX_PATH] = {};
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner   = state.hwnd;
        ofn.lpstrFilter = L"3D Models (*.obj;*.fbx;*.gltf;*.glb;*.dae)\0*.obj;*.fbx;*.gltf;*.glb;*.dae\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile   = fileBuf;
        ofn.nMaxFile    = MAX_PATH;
        ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&ofn)) {
            const std::filesystem::path chosen(fileBuf);
            AssetRecord rec{};
            if (state.assetDb && state.assetDb->ImportFile(chosen, rec, AssetType::Model)) {
                if (auto asset = state.assetDb->LoadModelAssetByGuid(rec.guid, state.modelError)) {
                    EntityId newRoot = kInvalidEntity;
                    if (ModelLoader::InstantiateAsset(asset, scene, newRoot)) {
                        state.selectedEntity = newRoot;
                    }
                }
            } else {
                EntityId newRoot = kInvalidEntity;
                if (ModelLoader::LoadHierarchy(state.device, state.context, chosen, scene, newRoot, state.modelError)) {
                    state.selectedEntity = newRoot;
                }
            }
        }
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        ImGui::SetTooltip("既存オブジェクトを消さずに新しいモデル階層を追加します");
    }

    ImGui::SameLine();
    if (ImGui::Button("+ Primitive")) {
        ImGui::OpenPopup("AddPrimitivePopup");
    }
    if (ImGui::BeginPopup("AddPrimitivePopup")) {
        auto spawnPrimitive = [&](const char* label, const Mesh* mesh, MeshSourceType src) {
            if (ImGui::MenuItem(label)) {
                const EntityId id = scene.CreateEntity(label);
                scene.SetPosition(id, { 1.5f, 0.6f, 0.0f });
                MeshRendererComponent mr{};
                mr.mesh        = mesh;
                mr.meshSource  = src;
                mr.albedo      = { 0.85f, 0.85f, 0.88f };
                mr.metallic    = 0.2f;
                mr.roughness   = 0.25f;
                mr.materialId  = 1;
                mr.lightingId  = 1;
                mr.outlineMask = 1;
                scene.AddMeshRenderer(id, mr);
                state.selectedEntity = id;
            }
        };
        spawnPrimitive("Sphere",      state.sphereMesh,   MeshSourceType::Sphere);
        spawnPrimitive("Cube",        state.cubeMesh,     MeshSourceType::Cube);
        spawnPrimitive("Tetrahedron", state.tetraMesh,    MeshSourceType::Tetrahedron);
        spawnPrimitive("Capsule",     state.capsuleMesh,  MeshSourceType::Capsule);
        spawnPrimitive("Cylinder",    state.cylinderMesh, MeshSourceType::Cylinder);
        spawnPrimitive("Cone",        state.coneMesh,     MeshSourceType::Cone);
        spawnPrimitive("Torus",       state.torusMesh,    MeshSourceType::Torus);
        ImGui::EndPopup();
    }

    ImGui::SameLine();
    if (ImGui::Button("+ Point")) {
        const EntityId ptId = scene.CreateEntity("PointLight");
        scene.SetPosition(ptId, { 1.5f, 1.5f, -1.5f });
        LightComponent lc{};
        lc.type      = LightType::Point;
        lc.color     = { 1.0f, 0.9f, 0.7f };
        lc.intensity = 5.0f;
        lc.range     = 8.0f;
        scene.AddLight(ptId, lc);
        state.selectedEntity = ptId;
    }

    ImGui::SameLine();
    if (ImGui::Button("+ Spot")) {
        const EntityId spId = scene.CreateEntity("SpotLight");
        scene.SetPosition(spId, { -2.0f, 2.5f, 1.5f });
        scene.SetRotationEulerDeg(spId, { 35.0f, 135.0f, 0.0f });
        LightComponent lc{};
        lc.type      = LightType::Spot;
        lc.color     = { 0.8f, 0.9f, 1.0f };
        lc.intensity = 8.0f;
        lc.range     = 12.0f;
        scene.AddLight(spId, lc);
        state.selectedEntity = spId;
    }

    ImGui::SameLine();
    if (ImGui::Button("+ Empty")) {
        state.selectedEntity = scene.CreateEntity("EmptyGroup");
    }

    // 選択中 Entity の複製・削除（Floor / SunLight は削除保護）
    const bool hasSelection = scene.IsValid(state.selectedEntity);
    const bool isProtected  = (state.selectedEntity == state.floorId || state.selectedEntity == state.sunId);
    if (hasSelection) {
        if (ImGui::Button("Duplicate")) {
            const EntityId copyId = scene.DuplicateEntity(state.selectedEntity);
            if (copyId != kInvalidEntity) {
                state.selectedEntity = copyId;
            }
        }
        ImGui::SameLine();
        if (isProtected) {
            ImGui::BeginDisabled();
            ImGui::Button("Delete (Protected)");
            ImGui::EndDisabled();
        } else if (ImGui::Button("Delete")) {
            scene.DestroyEntity(state.selectedEntity);
            state.selectedEntity = state.mainObjId;
        }
    }

    if (!state.modelError.empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", state.modelError.c_str());
    }

    ImGui::Separator();
    ImGui::TextDisabled("Drag & Drop で親子付け替え");

    ImGui::BeginChild("HierarchyTree", ImVec2(0, -32.0f), true);

    auto drawEntityNode = [&](auto& self, EntityId id) -> void {
        auto* h = scene.GetHierarchy(id);
        if (!h) {
            return;
        }
        ImGui::PushID(static_cast<int>(id));
        ImGui::Checkbox("##active", &h->active);
        ImGui::SameLine();

        ImGuiTreeNodeFlags nodeFlags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
        if (h->children.empty()) {
            nodeFlags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        }
        if (state.selectedEntity == id) {
            nodeFlags |= ImGuiTreeNodeFlags_Selected;
        }

        const bool opened = ImGui::TreeNodeEx("##node", nodeFlags, "%s", h->name.c_str());
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
            state.selectedEntity = id;
        }

        if (ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload("SCENE_ENTITY", &id, sizeof(EntityId));
            ImGui::Text("Move: %s", h->name.c_str());
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("SCENE_ENTITY")) {
                const EntityId droppedId = *static_cast<const EntityId*>(payload->Data);
                scene.SetParent(droppedId, id);
            }
            ImGui::EndDragDropTarget();
        }

        if (opened && !h->children.empty()) {
            const auto childrenCopy = h->children;
            for (EntityId child : childrenCopy) {
                self(self, child);
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    };

    const auto entitiesCopy = scene.GetEntities();
    for (EntityId id : entitiesCopy) {
        const auto* h = scene.GetHierarchy(id);
        if (h && h->parent == kInvalidEntity) {
            drawEntityNode(drawEntityNode, id);
        }
    }
    ImGui::EndChild();

    // ルートへの復帰用ドロップ領域
    ImGui::Button("Drop here to Unparent (Root)", ImVec2(-1.0f, 24.0f));
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("SCENE_ENTITY")) {
            const EntityId droppedId = *static_cast<const EntityId*>(payload->Data);
            scene.SetParent(droppedId, kInvalidEntity);
        }
        ImGui::EndDragDropTarget();
    }

    ImGui::End();
}
