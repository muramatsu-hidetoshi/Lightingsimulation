#include "InspectorPanel.h"
#include "../Core/AssetDatabase.h"
#include "../Scene/Scene.h"
#include "../Graphics/Material.h"
#include "../Graphics/Mesh.h"
#include "../Graphics/ModelLoader.h"
#include "../Graphics/RenderContext.h"
#include <commdlg.h>
#include <cstring>
#include <filesystem>

using namespace DirectX;

namespace {

    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> PickTextureFile(
        HWND hwnd,
        ID3D11Device* device,
        ID3D11DeviceContext* context,
        AssetDatabase* assetDb,
        bool isSrgb,
        std::string& outGuid
    ) {
        wchar_t texBuf[MAX_PATH] = {};
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner   = hwnd;
        ofn.lpstrFilter = L"Images (*.png;*.jpg;*.jpeg;*.tga;*.bmp)\0*.png;*.jpg;*.jpeg;*.tga;*.bmp\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile   = texBuf;
        ofn.nMaxFile    = MAX_PATH;
        ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&ofn)) {
            const std::filesystem::path chosen(texBuf);
            AssetRecord rec{};
            if (assetDb && assetDb->ImportFile(chosen, rec, AssetType::Texture)) {
                outGuid = rec.guid;
                return assetDb->LoadTextureByGuid(rec.guid, isSrgb);
            }
            outGuid.clear();
            return ModelLoader::LoadTextureFile(device, context, chosen, isSrgb);
        }
        return nullptr;
    }

} // namespace

void InspectorPanel::Draw(Scene& scene, RenderContext& ctx, EditorState& state) {
    if (!state.showInspector) {
        return;
    }

    ImGui::Begin("Inspector", &state.showInspector);

    // Gizmo ツールバー
    ImGui::Checkbox("Gizmo", &state.enableGizmo);
    if (state.enableGizmo) {
        ImGui::SameLine();
        if (ImGui::RadioButton("Move[1]", state.gizmoOp == ImGuizmo::TRANSLATE)) state.gizmoOp = ImGuizmo::TRANSLATE;
        ImGui::SameLine();
        if (ImGui::RadioButton("Rot[2]", state.gizmoOp == ImGuizmo::ROTATE)) state.gizmoOp = ImGuizmo::ROTATE;
        ImGui::SameLine();
        if (ImGui::RadioButton("Scale[3]", state.gizmoOp == ImGuizmo::SCALE)) state.gizmoOp = ImGuizmo::SCALE;

        if (state.gizmoOp != ImGuizmo::SCALE) {
            if (ImGui::RadioButton("Local", state.gizmoMode == ImGuizmo::LOCAL)) state.gizmoMode = ImGuizmo::LOCAL;
            ImGui::SameLine();
            if (ImGui::RadioButton("World", state.gizmoMode == ImGuizmo::WORLD)) state.gizmoMode = ImGuizmo::WORLD;
        }
    }
    ImGui::Separator();

    if (!scene.IsValid(state.selectedEntity)) {
        ImGui::TextDisabled("Hierarchy から Entity を選択してください");
        ImGui::End();
        return;
    }

    const EntityId id = state.selectedEntity;
    auto* h  = scene.GetHierarchy(id);
    auto* tr = scene.GetTransform(id);

    if (h) {
        ImGui::Checkbox("##active", &h->active);
        ImGui::SameLine();
        char nameBuf[128]{};
        strncpy_s(nameBuf, sizeof(nameBuf), h->name.c_str(), _TRUNCATE);
        if (ImGui::InputText("Name", nameBuf, sizeof(nameBuf))) {
            h->name = nameBuf;
        }
        ImGui::TextDisabled("Entity ID: %u", id);
        if (h->parent != kInvalidEntity) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Unparent (Root)")) {
                scene.SetParent(id, kInvalidEntity);
            }
        }
    }

    if (tr && ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
        XMFLOAT3 pos   = tr->position;
        XMFLOAT3 euler = tr->rotationEulerDeg;
        XMFLOAT3 scl   = tr->scale;

        if (ImGui::DragFloat3("Position", &pos.x, 0.05f)) {
            scene.SetPosition(id, pos);
        }
        if (ImGui::DragFloat3("Rotation (Deg)", &euler.x, 1.0f)) {
            scene.SetRotationEulerDeg(id, euler);
        }
        if (ImGui::DragFloat3("Scale", &scl.x, 0.05f, 0.001f, 20.0f)) {
            scene.SetScale(id, scl);
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
            ImGui::SetTooltip("非一様スケール時も WorldInvTranspose により法線が正しく保たれます");
        }
        if (ImGui::Button("Reset Transform")) {
            scene.SetPosition(id, { 0.0f, 0.0f, 0.0f });
            scene.SetRotationEulerDeg(id, { 0.0f, 0.0f, 0.0f });
            scene.SetScale(id, { 1.0f, 1.0f, 1.0f });
        }
    }

    if (auto* mr = scene.GetMeshRenderer(id)) {
        if (ImGui::CollapsingHeader("MeshRenderer (Node Material)", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::ColorEdit3("Albedo (Tint)", &mr->albedo.x);
            ImGui::SliderFloat("Metallic", &mr->metallic, 0.0f, 1.0f);
            ImGui::SliderFloat("Roughness", &mr->roughness, 0.04f, 1.0f);

            const int lid = static_cast<int>((std::min)(mr->lightingId, static_cast<uint32_t>(RenderContext::kMaxLightingLayers - 1)));
            const std::string lidPreview = std::to_string(lid) + ": " + ctx.lightingLayers[lid].name;
            if (ImGui::BeginCombo("Lighting Layer", lidPreview.c_str())) {
                for (int i = 0; i < static_cast<int>(RenderContext::kMaxLightingLayers); ++i) {
                    const std::string itemLabel = std::to_string(i) + ": " + ctx.lightingLayers[i].name;
                    if (ImGui::Selectable(itemLabel.c_str(), lid == i)) {
                        mr->lightingId = static_cast<uint32_t>(i);
                    }
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
                ImGui::SetTooltip("ライトの照射マスクやレイヤー別補正 (Direct/IBL/Shadow/Pitch/Tint) に紐づく番号です");
            }

            // 現在の Shading Model がライト計算をスキップする場合のガイド表示
            const MaterialShadingModel activeSm = (!mr->materials.empty() && mr->materials[0])
                ? mr->materials[0]->shadingModel
                : static_cast<MaterialShadingModel>(mr->materialId);
            if (activeSm == MaterialShadingModel::Unlit ||
                activeSm == MaterialShadingModel::MatCapClay ||
                activeSm == MaterialShadingModel::Hologram) {
                ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.30f, 1.0f),
                    "※ Unlit / MatCap / Hologram はライト非依存のため Layer 補正は無効です");
            }

            // このオブジェクトが属するレイヤーの設定をその場で直接編集可能にする
            if (ImGui::TreeNode("Layer Settings (Shared by same Layer ID)")) {
                auto& layer = ctx.lightingLayers[lid];
                ImGui::SliderFloat("Direct Scale##ins", &layer.directScale, 0.0f, 3.0f);
                ImGui::SliderFloat("IBL Scale##ins", &layer.iblScale, 0.0f, 3.0f);
                ImGui::SliderFloat("Shadow Strength##ins", &layer.shadowStrength, 0.0f, 1.0f);
                ImGui::SliderFloat("Pitch Scale (2.5D)##ins", &layer.pitchScale, 0.0f, 1.0f);
                ImGui::ColorEdit3("Layer Tint##ins", &layer.tintColor.x);
                ImGui::TreePop();
            }

            bool hasOutline = (mr->outlineMask != 0);
            if (ImGui::Checkbox("Outline Mask", &hasOutline)) {
                mr->outlineMask = hasOutline ? 1u : 0u;
            }
            ImGui::SameLine();
            ImGui::Checkbox("Cast Shadow", &mr->castShadow);

            ImGui::Checkbox("Use Textures", &mr->useTextures);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
                ImGui::SetTooltip("OFF にするとテクスチャを無視して上の Albedo / Metallic / Roughness で単色描画します");
            }

            if (ImGui::Button("Assign Albedo Texture...")) {
                std::string pickedGuid;
                if (auto srv = PickTextureFile(state.hwnd, state.device, state.context, state.assetDb, true, pickedGuid)) {
                    mr->overrideAlbedoSrv  = srv;
                    mr->overrideAlbedoGuid = pickedGuid;
                    mr->useTextures        = true;
                }
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
                ImGui::SetTooltip("このノード専用の上書き Albedo テクスチャを設定します（他ノードには影響しません）");
            }
            if (mr->overrideAlbedoSrv) {
                ImGui::SameLine();
                if (ImGui::Button("Clear Tex")) {
                    mr->overrideAlbedoSrv.Reset();
                    mr->overrideAlbedoGuid.clear();
                }
            }

            if (mr->materials.empty()) {
                int mid = static_cast<int>(mr->materialId);
                if (ImGui::BeginCombo("Shading Model", GetShadingModelName(static_cast<MaterialShadingModel>(mid)))) {
                    for (int m = 0; m < static_cast<int>(MaterialShadingModel::Count); ++m) {
                        const bool selected = (mid == m);
                        if (ImGui::Selectable(GetShadingModelName(static_cast<MaterialShadingModel>(m)), selected)) {
                            mr->materialId = static_cast<uint32_t>(m);
                        }
                    }
                    ImGui::EndCombo();
                }
                if (ImGui::Button("+ Create Material Slot")) {
                    auto mat = std::make_shared<Material>();
                    mat->name         = "CustomMaterial";
                    mat->shadingModel = static_cast<MaterialShadingModel>(mr->materialId);
                    mat->baseColor    = mr->albedo;
                    mat->metallic     = mr->metallic;
                    mat->roughness    = mr->roughness;
                    mat->albedoSrv    = mr->overrideAlbedoSrv;
                    mr->materials.push_back(std::move(mat));
                    mr->albedo    = { 1.0f, 1.0f, 1.0f };
                    mr->metallic  = 1.0f;
                    mr->roughness = 1.0f;
                }
            } else {
                ImGui::Separator();
                ImGui::Text("Material Slots (%zu)", mr->materials.size());
                for (size_t si = 0; si < mr->materials.size(); ++si) {
                    auto& mat = mr->materials[si];
                    if (!mat) {
                        continue;
                    }
                    ImGui::PushID(static_cast<int>(si));
                    const long refCount = mat.use_count();
                    std::string headerLabel = "Slot[" + std::to_string(si) + "] " + mat->name;
                    if (refCount > 1) {
                        headerLabel += " (Shared x" + std::to_string(refCount) + ")";
                    }
                    if (ImGui::TreeNodeEx(headerLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                        if (refCount > 1) {
                            if (ImGui::SmallButton("Make Unique")) {
                                mat = mat->Clone();
                            }
                            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
                                ImGui::SetTooltip("共有中のマテリアルを複製し、このノード専用の独立インスタンスにします");
                            }
                        }

                        int smIdx = static_cast<int>(mat->shadingModel);
                        if (ImGui::BeginCombo("Shading Model", GetShadingModelName(mat->shadingModel))) {
                            for (int m = 0; m < static_cast<int>(MaterialShadingModel::Count); ++m) {
                                const auto candidate = static_cast<MaterialShadingModel>(m);
                                if (ImGui::Selectable(GetShadingModelName(candidate), smIdx == m)) {
                                    mat->shadingModel = candidate;
                                }
                            }
                            ImGui::EndCombo();
                        }

                        ImGui::ColorEdit3("Base Color", &mat->baseColor.x);
                        ImGui::SliderFloat("Mat Metallic", &mat->metallic, 0.0f, 1.0f);
                        ImGui::SliderFloat("Mat Roughness", &mat->roughness, 0.04f, 1.0f);
                        ImGui::Checkbox("Transparent (Forward)", &mat->transparent);
                        if (mat->transparent) {
                            ImGui::SliderFloat("Opacity", &mat->opacity, 0.02f, 1.0f);
                        }
                        ImGui::DragFloat2("UV Scale", &mat->uvScale.x, 0.05f, 0.01f, 32.0f);
                        ImGui::DragFloat2("UV Offset", &mat->uvOffset.x, 0.01f, -10.0f, 10.0f);

                        // 選択中の Shading Model 固有パラメータのみ表示
                        switch (mat->shadingModel) {
                        case MaterialShadingModel::MatCapClay:
                            ImGui::Separator();
                            ImGui::ColorEdit3("Clay Base Color", &mat->clayBaseColor.x);
                            ImGui::SliderFloat("Clay Rim Power", &mat->clayRimPower, 0.5f, 8.0f);
                            break;
                        case MaterialShadingModel::Hologram:
                            ImGui::Separator();
                            ImGui::ColorEdit3("Hologram Color", &mat->hologramColor.x);
                            ImGui::SliderFloat("Scan Freq", &mat->hologramScanFreq, 2.0f, 80.0f);
                            ImGui::SliderFloat("Scan Speed", &mat->hologramSpeed, 0.0f, 15.0f);
                            ImGui::SliderFloat("Dither Alpha Cut", &mat->hologramDither, 0.0f, 0.9f);
                            break;
                        case MaterialShadingModel::RimAnime:
                            ImGui::Separator();
                            ImGui::ColorEdit3("Anime Rim Color", &mat->animeRimColor.x);
                            ImGui::SliderFloat("Anime Rim Power", &mat->animeRimPower, 0.5f, 8.0f);
                            ImGui::SliderFloat("Anime Rim Intensity", &mat->animeRimIntensity, 0.0f, 5.0f);
                            break;
                        case MaterialShadingModel::SubsurfaceScattering:
                            ImGui::Separator();
                            ImGui::ColorEdit3("SSS Color", &mat->sssColor.x);
                            ImGui::SliderFloat("SSS Wrap", &mat->sssWrap, 0.05f, 1.0f);
                            ImGui::SliderFloat("SSS Strength", &mat->sssStrength, 0.0f, 3.0f);
                            break;
                        case MaterialShadingModel::Painterly:
                            ImGui::Separator();
                            ImGui::SliderFloat("Color Bands", &mat->painterlyBands, 2.0f, 12.0f);
                            ImGui::SliderFloat("Brush Size (px)", &mat->painterlyBrushScale, 2.0f, 48.0f);
                            ImGui::SliderFloat("Brush Jitter", &mat->painterlyJitter, 0.0f, 1.0f);
                            break;
                        case MaterialShadingModel::ComicHalftone:
                            ImGui::Separator();
                            ImGui::ColorEdit3("Ink Color", &mat->comicInkColor.x);
                            ImGui::SliderFloat("Dot Scale (px)", &mat->comicDotScale, 4.0f, 24.0f);
                            ImGui::SliderFloat("Dot Threshold", &mat->comicDotThreshold, 0.1f, 0.95f);
                            ImGui::SliderFloat("Hatch Scale (px)", &mat->comicHatchScale, 3.0f, 20.0f);
                            ImGui::SliderFloat("Hatch Threshold", &mat->comicHatchThreshold, 0.05f, 0.8f);
                            break;
                        default:
                            break;
                        }

                        auto drawTexRow = [&](
                            const char* label,
                            Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& srv,
                            std::string& texGuid,
                            bool isSrgb
                        ) {
                            ImGui::PushID(label);
                            ImGui::Text("%s: %s", label, srv ? "Assigned" : "None");
                            if (state.assetDb && ImGui::BeginDragDropTarget()) {
                                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("ASSET_GUID")) {
                                    const std::string droppedGuid(static_cast<const char*>(payload->Data));
                                    if (const auto* rec = state.assetDb->FindByGuid(droppedGuid); rec && rec->type == AssetType::Texture) {
                                        if (auto loaded = state.assetDb->LoadTextureByGuid(droppedGuid, isSrgb)) {
                                            srv             = loaded;
                                            texGuid         = droppedGuid;
                                            mr->useTextures = true;
                                        }
                                    }
                                }
                                ImGui::EndDragDropTarget();
                            }
                            ImGui::SameLine();
                            if (ImGui::SmallButton("Change...")) {
                                std::string pickedGuid;
                                if (auto picked = PickTextureFile(state.hwnd, state.device, state.context, state.assetDb, isSrgb, pickedGuid)) {
                                    srv             = picked;
                                    texGuid         = pickedGuid;
                                    mr->useTextures = true;
                                }
                            }
                            if (srv) {
                                ImGui::SameLine();
                                if (ImGui::SmallButton("Clear")) {
                                    srv.Reset();
                                    texGuid.clear();
                                }
                            }
                            ImGui::PopID();
                        };

                        drawTexRow("Albedo Tex", mat->albedoSrv, mat->albedoTexGuid, true);
                        drawTexRow("Normal Tex", mat->normalSrv, mat->normalTexGuid, false);
                        drawTexRow("MR Tex    ", mat->metallicRoughnessSrv, mat->mrTexGuid, false);

                        ImGui::TreePop();
                    }
                    ImGui::PopID();
                }
            }

            if (mr->mesh) {
                const auto& mats = mr->mesh->GetMaterials();
                for (size_t mi = 0; mi < mats.size(); ++mi) {
                    const auto& m = mats[mi];
                    ImGui::TextDisabled("AssetMat[%zu] %s | UV Ch:%d (Sets:%u) Range:(%.2f,%.2f)-(%.2f,%.2f)",
                        mi, m.name.c_str(), m.uvChannel, m.uvSetCount,
                        m.uvMin.x, m.uvMin.y, m.uvMax.x, m.uvMax.y);
                }
            }
        }
    }

    if (auto* lc = scene.GetLight(id)) {
        if (ImGui::CollapsingHeader("LightComponent", ImGuiTreeNodeFlags_DefaultOpen)) {
            const char* typeNames[] = {
                "Directional", "Point", "Spot", "Area (Rect)", "Tube (Capsule)",
                "Hemisphere", "Projector (Cookie)", "Area (Disk)", "Sphere Area", "Ring Light", "IES Profile"
            };
            int typeIdx = static_cast<int>(lc->type);
            if (ImGui::Combo("Light Type", &typeIdx, typeNames, IM_ARRAYSIZE(typeNames))) {
                lc->type = static_cast<LightType>(typeIdx);
            }
            ImGui::ColorEdit3(lc->type == LightType::Hemisphere ? "Sky Color" : "Light Color", &lc->color.x);
            if (lc->type == LightType::Hemisphere) {
                ImGui::ColorEdit3("Ground Color", &lc->secondaryColor.x);
            }
            ImGui::SliderFloat("Light Intensity", &lc->intensity, 0.0f, 30.0f);

            const bool supportsShadow =
                (lc->type == LightType::Directional || lc->type == LightType::Point     ||
                 lc->type == LightType::Spot        || lc->type == LightType::Projector ||
                 lc->type == LightType::IES         || lc->type == LightType::AreaRect  ||
                 lc->type == LightType::AreaDisk    || lc->type == LightType::AreaSphere);
            if (supportsShadow) {
                bool castShadow = (lc->shadowIndex >= 0);
                if (ImGui::Checkbox("Cast Shadow", &castShadow)) {
                    lc->shadowIndex = castShadow ? 0 : -1;
                }
            }

            if (lc->type != LightType::Directional && lc->type != LightType::Hemisphere) {
                ImGui::SliderFloat("Light Range", &lc->range, 0.5f, 30.0f);
            }
            if (lc->type == LightType::Spot || lc->type == LightType::Projector) {
                ImGui::SliderFloat("Inner Deg", &lc->innerDeg, 1.0f, 80.0f);
                ImGui::SliderFloat("Outer Deg", &lc->outerDeg, 2.0f, 89.0f);
            }
            if (lc->type == LightType::AreaRect) {
                ImGui::SliderFloat("Area Width",  &lc->areaSize.x, 0.1f, 10.0f);
                ImGui::SliderFloat("Area Height", &lc->areaSize.y, 0.1f, 10.0f);
            } else if (lc->type == LightType::AreaDisk) {
                ImGui::SliderFloat("Disk Radius", &lc->areaSize.x, 0.1f, 5.0f);
            } else if (lc->type == LightType::AreaSphere) {
                ImGui::SliderFloat("Sphere Radius", &lc->areaSize.x, 0.05f, 3.0f);
            } else if (lc->type == LightType::AreaRing) {
                ImGui::SliderFloat("Outer Radius", &lc->areaSize.x, 0.2f, 5.0f);
                ImGui::SliderFloat("Inner Radius", &lc->areaSize.y, 0.05f, (std::max)(0.05f, lc->areaSize.x - 0.05f));
            } else if (lc->type == LightType::Tube) {
                ImGui::SliderFloat("Tube Length", &lc->areaSize.x, 0.1f, 10.0f);
                ImGui::SliderFloat("Tube Radius", &lc->areaSize.y, 0.02f, 2.0f);
            } else if (lc->type == LightType::IES) {
                const char* iesModes[] = { "Downlight (3-Lobe)", "Batwing (Street)", "Starburst (6-Petal)", "Custom 1D Texture" };
                int modeIdx = (lc->cookieMode == -2) ? 0 : (lc->cookieMode == -3 ? 1 : (lc->cookieMode == -4 ? 2 : 3));
                if (ImGui::Combo("IES Profile", &modeIdx, iesModes, 4)) {
                    lc->cookieMode = (modeIdx == 0) ? -2 : (modeIdx == 1 ? -3 : (modeIdx == 2 ? -4 : 0));
                }
            }

            if (lc->type == LightType::Projector || lc->type == LightType::AreaRect || lc->type == LightType::AreaDisk) {
                if (lc->type == LightType::Projector) {
                    const char* cookieModes[] = { "Window Grid", "Stained Glass", "Circle Gobo", "Custom Texture" };
                    int modeIdx = (lc->cookieMode == -2) ? 0 : (lc->cookieMode == -3 ? 1 : (lc->cookieMode == -4 ? 2 : 3));
                    if (ImGui::Combo("Cookie Pattern", &modeIdx, cookieModes, 4)) {
                        lc->cookieMode = (modeIdx == 0) ? -2 : (modeIdx == 1 ? -3 : (modeIdx == 2 ? -4 : 0));
                    }
                } else {
                    const char* areaTexModes[] = { "Solid (None)", "Window Grid", "Stained Glass", "Circle Gobo", "Custom Texture" };
                    int modeIdx = (lc->cookieMode == -1) ? 0 : (lc->cookieMode == -2 ? 1 : (lc->cookieMode == -3 ? 2 : (lc->cookieMode == -4 ? 3 : 4)));
                    if (ImGui::Combo("Area Texture", &modeIdx, areaTexModes, 5)) {
                        lc->cookieMode = (modeIdx == 0) ? -1 : (modeIdx == 1 ? -2 : (modeIdx == 2 ? -3 : (modeIdx == 3 ? -4 : 0)));
                    }
                }
            }

            if ((lc->type == LightType::Projector || lc->type == LightType::AreaRect ||
                 lc->type == LightType::AreaDisk  || lc->type == LightType::IES) && lc->cookieMode == 0) {
                ImGui::Text("Cookie Tex: %s", lc->cookieSrv ? "Assigned" : "None");
                if (state.assetDb && ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("ASSET_GUID")) {
                        const std::string droppedGuid(static_cast<const char*>(payload->Data));
                        if (const auto* rec = state.assetDb->FindByGuid(droppedGuid); rec && rec->type == AssetType::Texture) {
                            if (auto tex = state.assetDb->LoadTextureByGuid(droppedGuid, true)) {
                                lc->cookieSrv     = tex;
                                lc->cookieTexGuid = droppedGuid;
                            }
                        }
                    }
                    ImGui::EndDragDropTarget();
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Pick Tex...")) {
                    std::string pickedGuid;
                    if (auto picked = PickTextureFile(state.hwnd, state.device, state.context, state.assetDb, true, pickedGuid)) {
                        lc->cookieSrv     = picked;
                        lc->cookieTexGuid = pickedGuid;
                    }
                }
                if (lc->cookieSrv) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Clear##cookie")) {
                        lc->cookieSrv.Reset();
                        lc->cookieTexGuid.clear();
                    }
                }
            }

            ImGui::Separator();
            bool maskAll = (lc->lightingMask == 0);
            if (ImGui::Checkbox("Lighting Mask: All (0)", &maskAll)) {
                lc->lightingMask = maskAll ? 0u : 0xFFu;
            }
            if (!maskAll) {
                for (int bit = 0; bit < static_cast<int>(RenderContext::kMaxLightingLayers); ++bit) {
                    bool on = ((lc->lightingMask & (1u << bit)) != 0);
                    const std::string cbLabel = std::to_string(bit) + ": " + ctx.lightingLayers[bit].name;
                    if (ImGui::Checkbox(cbLabel.c_str(), &on)) {
                        if (on) {
                            lc->lightingMask |= (1u << bit);
                        } else {
                            lc->lightingMask &= ~(1u << bit);
                        }
                    }
                    if ((bit % 2) == 0) {
                        ImGui::SameLine(180.0f);
                    }
                }
            }
        }
    }

    if (auto* anim = scene.GetAnimator(id)) {
        if (ImGui::CollapsingHeader("Animator", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (anim->modelAsset) {
                const auto& baseClips  = anim->modelAsset->animations;
                const size_t baseCount = baseClips.size();
                const size_t totalCount = baseCount + anim->extraClips.size();

                auto getClipAt = [&](size_t idx) -> const AnimationClip* {
                    return (idx < baseCount) ? &baseClips[idx] : &anim->extraClips[idx - baseCount];
                };

                if (totalCount > 0) {
                    const int32_t safeIdx = std::clamp(anim->clipIndex, 0, static_cast<int32_t>(totalCount) - 1);
                    const AnimationClip* activeClip = getClipAt(static_cast<size_t>(safeIdx));
                    if (ImGui::BeginCombo("Clip", activeClip->name.c_str())) {
                        for (size_t ci = 0; ci < totalCount; ++ci) {
                            const auto* c = getClipAt(ci);
                            const std::string itemLabel = c->name + "##clip" + std::to_string(ci);
                            if (ImGui::Selectable(itemLabel.c_str(), safeIdx == static_cast<int32_t>(ci))) {
                                anim->clipIndex   = static_cast<int32_t>(ci);
                                anim->currentTime = 0.0f;
                            }
                        }
                        ImGui::EndCombo();
                    }

                    if (ImGui::Button(anim->playing ? "Pause" : "Play")) {
                        anim->playing = !anim->playing;
                    }
                    ImGui::SameLine();
                    ImGui::Checkbox("Loop", &anim->loop);
                    ImGui::SameLine();
                    ImGui::Checkbox("Bind Pose", &anim->bindPose);

                    const float durSec = (std::max)(activeClip->GetDurationSeconds(), 0.001f);
                    ImGui::SliderFloat("Time (s)", &anim->currentTime, 0.0f, durSec, "%.2f");
                    ImGui::SliderFloat("Speed", &anim->speed, -2.0f, 3.0f, "%.2fx");
                } else {
                    ImGui::TextDisabled("No animation clips.");
                }

                auto appendAnimByGuid = [&](const std::string& animGuid) {
                    if (!state.assetDb || animGuid.empty()) {
                        return;
                    }
                    std::vector<AnimationClip> loaded;
                    std::string err;
                    if (state.assetDb->LoadAnimationClipsByGuid(animGuid, loaded, err) && !loaded.empty()) {
                        const int32_t firstNewIdx = static_cast<int32_t>(baseCount + anim->extraClips.size());
                        anim->extraAnimGuids.push_back(animGuid);
                        for (auto& c : loaded) {
                            anim->extraClips.push_back(std::move(c));
                        }
                        anim->clipIndex   = firstNewIdx;
                        anim->currentTime = 0.0f;
                        anim->playing     = true;
                        anim->bindPose    = false;
                    } else if (!err.empty()) {
                        state.modelError = err;
                    }
                };

                if (ImGui::Button("+ Add Animation...")) {
                    wchar_t fileBuf[MAX_PATH] = {};
                    OPENFILENAMEW ofn{};
                    ofn.lStructSize = sizeof(ofn);
                    ofn.hwndOwner   = state.hwnd;
                    ofn.lpstrFilter = L"Animation Models (*.fbx;*.gltf;*.glb;*.dae)\0*.fbx;*.gltf;*.glb;*.dae\0All Files (*.*)\0*.*\0";
                    ofn.lpstrFile   = fileBuf;
                    ofn.nMaxFile    = MAX_PATH;
                    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                    if (GetOpenFileNameW(&ofn)) {
                        AssetRecord rec{};
                        if (state.assetDb && state.assetDb->ImportFile(std::filesystem::path(fileBuf), rec, AssetType::Model)) {
                            appendAnimByGuid(rec.guid);
                        }
                    }
                }
                if (state.assetDb && ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("ASSET_GUID")) {
                        const std::string droppedGuid(static_cast<const char*>(payload->Data));
                        if (const auto* rec = state.assetDb->FindByGuid(droppedGuid); rec && rec->type == AssetType::Model) {
                            appendAnimByGuid(droppedGuid);
                        }
                    }
                    ImGui::EndDragDropTarget();
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
                    ImGui::SetTooltip("別 FBX (Mixamo 等) からモーションのみ追加します（Project からのドロップにも対応）");
                }
                if (!anim->extraClips.empty()) {
                    ImGui::SameLine();
                    if (ImGui::Button("Clear Extra")) {
                        anim->extraAnimGuids.clear();
                        anim->extraClips.clear();
                        anim->clipIndex = 0;
                    }
                }

                if (anim->modelAsset->skeleton) {
                    ImGui::TextDisabled("Bones: %zu | Clips: %zu", anim->modelAsset->skeleton->bones.size(), totalCount);
                }
            }
        }
    }

    ImGui::End();
}
