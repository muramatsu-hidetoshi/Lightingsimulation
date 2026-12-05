#include "ProjectPanel.h"
#include "../Core/AssetDatabase.h"
#include "../Core/JsonUtil.h"
#include "../Core/SceneSerializer.h"
#include "../Graphics/ModelLoader.h"
#include "../Graphics/RenderContext.h"
#include "../Scene/Scene.h"
#include <algorithm>
#include <cctype>
#include <commdlg.h>
#include <cstring>
#include <filesystem>
#include <vector>

namespace {

bool MatchesFilter(const std::string& text, const char* filter) {
    if (!filter || filter[0] == '\0') {
        return true;
    }
    std::string lowerText   = text;
    std::string lowerFilter = filter;
    for (char& c : lowerText)   c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (char& c : lowerFilter) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return lowerText.find(lowerFilter) != std::string::npos;
}

/// ImDrawList でフォルダ・アセットアイコンを描画する。
void DrawFolderIcon(ImDrawList* dl, ImVec2 minP, ImVec2 maxP, ImU32 colFill, ImU32 colBorder) {
    const float w = maxP.x - minP.x;
    const float h = maxP.y - minP.y;
    const ImVec2 tabMin(minP.x + w * 0.08f, minP.y + h * 0.16f);
    const ImVec2 tabMax(minP.x + w * 0.45f, minP.y + h * 0.34f);
    const ImVec2 bodyMin(minP.x + w * 0.08f, minP.y + h * 0.26f);
    const ImVec2 bodyMax(minP.x + w * 0.92f, minP.y + h * 0.84f);
    dl->AddRectFilled(tabMin, tabMax, colFill, 3.0f);
    dl->AddRectFilled(bodyMin, bodyMax, colFill, 4.0f);
    dl->AddRect(bodyMin, bodyMax, colBorder, 4.0f, 0, 1.5f);
}

void DrawAssetBadgeIcon(ImDrawList* dl, ImVec2 minP, ImVec2 maxP, AssetType type) {
    const float w = maxP.x - minP.x;
    const float h = maxP.y - minP.y;
    const ImVec2 center((minP.x + maxP.x) * 0.5f, (minP.y + maxP.y) * 0.5f);

    ImU32 bgCol     = IM_COL32(50, 55, 65, 255);
    ImU32 accentCol = IM_COL32(180, 180, 190, 255);
    const char* tag = "FILE";

    if (type == AssetType::Model) {
        bgCol     = IM_COL32(38, 64, 92, 255);
        accentCol = IM_COL32(110, 200, 255, 255);
        tag       = "3D";
    } else if (type == AssetType::Material) {
        bgCol     = IM_COL32(78, 48, 86, 255);
        accentCol = IM_COL32(230, 145, 255, 255);
        tag       = "MAT";
    } else if (type == AssetType::Scene) {
        bgCol     = IM_COL32(86, 66, 32, 255);
        accentCol = IM_COL32(255, 205, 90, 255);
        tag       = "SCN";
    }

    dl->AddRectFilled(minP, maxP, bgCol, 6.0f);
    dl->AddRect(minP, maxP, accentCol, 6.0f, 0, 1.5f);

    if (type == AssetType::Model) {
        // 簡易ワイヤーキューブ風アイコン
        const float r = (std::min)(w, h) * 0.24f;
        ImVec2 top(center.x, center.y - r);
        ImVec2 mid(center.x, center.y);
        ImVec2 bot(center.x, center.y + r);
        ImVec2 tl(center.x - r * 0.86f, center.y - r * 0.45f);
        ImVec2 tr(center.x + r * 0.86f, center.y - r * 0.45f);
        ImVec2 bl(center.x - r * 0.86f, center.y + r * 0.45f);
        ImVec2 br(center.x + r * 0.86f, center.y + r * 0.45f);
        dl->AddQuad(top, tr, mid, tl, accentCol, 1.5f);
        dl->AddQuad(tl, mid, bot, bl, accentCol, 1.5f);
        dl->AddQuad(mid, tr, br, bot, accentCol, 1.5f);
    } else if (type == AssetType::Material) {
        // マテリアル球風アイコン
        const float r = (std::min)(w, h) * 0.26f;
        dl->AddCircleFilled(center, r, IM_COL32(130, 80, 150, 255), 24);
        dl->AddCircleFilled(ImVec2(center.x - r * 0.3f, center.y - r * 0.3f), r * 0.25f, IM_COL32(255, 230, 255, 220), 12);
        dl->AddCircle(center, r, accentCol, 24, 1.5f);
    } else {
        // シーン / ドキュメント風アイコン
        const float rw = w * 0.24f;
        const float rh = h * 0.28f;
        dl->AddRect(ImVec2(center.x - rw, center.y - rh), ImVec2(center.x + rw, center.y + rh), accentCol, 3.0f, 0, 1.5f);
        dl->AddLine(ImVec2(center.x - rw * 0.6f, center.y - rh * 0.2f), ImVec2(center.x + rw * 0.6f, center.y - rh * 0.2f), accentCol, 1.5f);
        dl->AddLine(ImVec2(center.x - rw * 0.6f, center.y + rh * 0.25f), ImVec2(center.x + rw * 0.4f, center.y + rh * 0.25f), accentCol, 1.5f);
    }

    dl->AddText(ImVec2(minP.x + 5.0f, minP.y + 3.0f), accentCol, tag);
}

void DrawDirectoryTreeRecursive(
    const std::filesystem::path& absDir,
    const std::filesystem::path& assetsRoot,
    std::filesystem::path& currentRelDir
) {
    std::error_code ec;
    std::vector<std::filesystem::path> subDirs;
    for (const auto& entry : std::filesystem::directory_iterator(absDir, ec)) {
        if (entry.is_directory(ec)) {
            subDirs.push_back(entry.path());
        }
    }
    std::sort(subDirs.begin(), subDirs.end());

    const std::filesystem::path rel = std::filesystem::relative(absDir, assetsRoot, ec);
    const std::filesystem::path normRel = (rel == ".") ? std::filesystem::path{} : rel;
    const std::string label = normRel.empty() ? "assets" : JsonUtil::PathToUtf8(absDir.filename());

    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
    if (normRel.empty()) {
        flags |= ImGuiTreeNodeFlags_DefaultOpen;
    }
    if (subDirs.empty()) {
        flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    }
    if (currentRelDir == normRel) {
        flags |= ImGuiTreeNodeFlags_Selected;
    }

    const bool open = ImGui::TreeNodeEx(label.c_str(), flags);
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
        currentRelDir = normRel;
    }

    if (open && !subDirs.empty()) {
        for (const auto& sub : subDirs) {
            DrawDirectoryTreeRecursive(sub, assetsRoot, currentRelDir);
        }
        ImGui::TreePop();
    }
}

} // namespace

void ProjectPanel::Draw(
    Scene& scene,
    RenderContext& ctx,
    EditorState& state,
    const PipelinePasses& passes
) {
    if (!state.showProject) {
        return;
    }

    ImGui::Begin("Project", &state.showProject);

    if (!state.assetDb) {
        ImGui::TextDisabled("AssetDatabase not initialized.");
        ImGui::End();
        return;
    }

    static std::filesystem::path currentRelDir;
    static float                 tileSize      = 76.0f;
    static char                  searchBuf[64] = "";

    // 上部ツールバー
    if (ImGui::Button("Import...")) {
        wchar_t fileBuf[MAX_PATH] = {};
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner   = state.hwnd;
        ofn.lpstrFilter = L"Assets (*.fbx;*.gltf;*.glb;*.obj;*.png;*.jpg;*.tga;*.bmp)\0*.fbx;*.gltf;*.glb;*.obj;*.png;*.jpg;*.jpeg;*.tga;*.bmp\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile   = fileBuf;
        ofn.nMaxFile    = MAX_PATH;
        ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&ofn)) {
            AssetRecord rec{};
            if (!state.assetDb->ImportFile(std::filesystem::path(fileBuf), rec)) {
                state.modelError = "Failed to import asset.";
            } else {
                state.modelError.clear();
            }
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Refresh")) {
        state.assetDb->Refresh();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(95.0f);
    ImGui::InputTextWithHint("##SearchAsset", "Search...", searchBuf, sizeof(searchBuf));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(70.0f);
    ImGui::SliderFloat("##TileSize", &tileSize, 52.0f, 128.0f, "Size %.0f");

    // 2行目: ハイライト付き SceneName + Save / Load Scene
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(ImVec4(0.45f, 0.78f, 1.0f, 1.0f), "Scene:");
    ImGui::SameLine();

    char sceneNameBuf[64]{};
    strncpy_s(sceneNameBuf, sizeof(sceneNameBuf), state.currentSceneName.c_str(), _TRUNCATE);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.32f, 0.62f, 0.95f, 0.90f));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.14f, 0.20f, 0.30f, 1.0f));
    ImGui::SetNextItemWidth((std::max)(80.0f, ImGui::GetContentRegionAvail().x - 195.0f));
    if (ImGui::InputTextWithHint("##SceneName", "Scene Name...", sceneNameBuf, sizeof(sceneNameBuf))) {
        state.currentSceneName = sceneNameBuf;
    }
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        ImGui::SetTooltip("現在のシーン名（Save Scene 時のファイル名になります）");
    }

    ImGui::SameLine();
    if (ImGui::Button("Save Scene")) {
        const std::string safeName = state.currentSceneName.empty() ? std::string("default") : state.currentSceneName;
        const std::filesystem::path savePath = state.assetDb->GetAssetsRoot() / "Scenes" / (safeName + ".scene.json");
        std::string err;
        if (SceneSerializer::SaveScene(savePath, scene, ctx, passes, state, err)) {
            state.presetStatus = "Scene Saved: " + JsonUtil::PathToUtf8(savePath.filename());
            state.modelError.clear();
        } else {
            state.modelError = err;
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Load Scene...")) {
        if (state.isDirty) {
            state.pendingDiscardAction = EditorState::PendingDiscardAction::OpenSceneDialog;
        } else {
            wchar_t fileBuf[MAX_PATH] = {};
            const auto scenesDir = state.assetDb->GetAssetsRoot() / "Scenes";
            const std::wstring initDir = scenesDir.wstring();
            OPENFILENAMEW ofn{};
            ofn.lStructSize     = sizeof(ofn);
            ofn.hwndOwner       = state.hwnd;
            ofn.lpstrFilter     = L"Scene JSON (*.scene.json)\0*.scene.json\0All Files (*.*)\0*.*\0";
            ofn.lpstrInitialDir = initDir.c_str();
            ofn.lpstrFile       = fileBuf;
            ofn.nMaxFile        = MAX_PATH;
            ofn.Flags           = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
            if (GetOpenFileNameW(&ofn)) {
                std::string err;
                if (!SceneSerializer::LoadScene(std::filesystem::path(fileBuf), scene, ctx, passes, state, err)) {
                    state.modelError = err;
                } else {
                    state.modelError.clear();
                }
            }
        }
    }

    ImGui::Separator();

    const float treeW = std::clamp(ImGui::GetContentRegionAvail().x * 0.34f, 100.0f, 160.0f);

    // 左ペイン: フォルダツリー
    ImGui::BeginChild("FolderTreePane", ImVec2(treeW, 0.0f), true);
    DrawDirectoryTreeRecursive(state.assetDb->GetAssetsRoot(), state.assetDb->GetAssetsRoot(), currentRelDir);
    ImGui::EndChild();

    ImGui::SameLine();

    // 右ペイン: パンくず + グラフィカルタイルグリッド
    ImGui::BeginChild("AssetGridPane", ImVec2(0.0f, 0.0f), true);

    if (ImGui::SmallButton("assets")) {
        currentRelDir.clear();
    }
    if (!currentRelDir.empty()) {
        std::filesystem::path accum;
        for (const auto& part : currentRelDir) {
            accum /= part;
            ImGui::SameLine();
            ImGui::TextDisabled(">");
            ImGui::SameLine();
            if (ImGui::SmallButton(JsonUtil::PathToUtf8(part).c_str())) {
                currentRelDir = accum;
            }
        }
    }
    ImGui::Separator();

    const std::filesystem::path activeAbsDir = currentRelDir.empty()
        ? state.assetDb->GetAssetsRoot()
        : (state.assetDb->GetAssetsRoot() / currentRelDir);

    std::error_code ec;
    std::vector<std::filesystem::path> subDirs;
    for (const auto& entry : std::filesystem::directory_iterator(activeAbsDir, ec)) {
        if (entry.is_directory(ec)) {
            subDirs.push_back(entry.path());
        }
    }
    std::sort(subDirs.begin(), subDirs.end());

    const float padding   = 12.0f;
    const float cellWidth = tileSize + padding;
    const float availW    = ImGui::GetContentRegionAvail().x;
    const int   columns   = (std::max)(1, static_cast<int>(availW / cellWidth));
    int         colIdx    = 0;

    auto advanceGrid = [&]() {
        ++colIdx;
        if (colIdx < columns) {
            ImGui::SameLine();
        } else {
            colIdx = 0;
        }
    };

    const bool searching = (searchBuf[0] != '\0');

    // サブフォルダタイル（検索中は非表示）
    if (!searching) {
        for (const auto& dir : subDirs) {
            const std::string dirName = JsonUtil::PathToUtf8(dir.filename());
            ImGui::PushID(dirName.c_str());
            ImGui::BeginGroup();

            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            const ImVec2 p1(p0.x + tileSize, p0.y + tileSize);
            ImGui::InvisibleButton("##folderBtn", ImVec2(tileSize, tileSize));
            const bool hovered = ImGui::IsItemHovered();
            if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                currentRelDir = std::filesystem::relative(dir, state.assetDb->GetAssetsRoot(), ec);
            }

            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImU32 fillCol   = hovered ? IM_COL32(235, 195, 95, 255) : IM_COL32(205, 165, 75, 255);
            const ImU32 borderCol = hovered ? IM_COL32(255, 235, 160, 255) : IM_COL32(150, 115, 45, 255);
            DrawFolderIcon(dl, p0, p1, fillCol, borderCol);

            ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + tileSize);
            ImGui::TextUnformatted(dirName.c_str());
            ImGui::PopTextWrapPos();

            ImGui::EndGroup();
            ImGui::PopID();
            advanceGrid();
        }
    }

    // アセットタイル
    for (const auto& rec : state.assetDb->GetRecords()) {
        if (searching) {
            if (!MatchesFilter(rec.name, searchBuf)) {
                continue;
            }
        } else {
            const std::filesystem::path parentRel = rec.relativePath.parent_path();
            if (parentRel != currentRelDir) {
                continue;
            }
        }

        ImGui::PushID(rec.guid.c_str());
        ImGui::BeginGroup();

        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const ImVec2 p1(p0.x + tileSize, p0.y + tileSize);
        ImDrawList* dl = ImGui::GetWindowDrawList();

        if (rec.type == AssetType::Texture) {
            auto srv = state.assetDb->LoadTextureByGuid(rec.guid, true);
            if (srv) {
                ImGui::Image(reinterpret_cast<ImTextureID>(srv.Get()), ImVec2(tileSize, tileSize));
                dl->AddRect(p0, p1, IM_COL32(95, 195, 115, 200), 4.0f, 0, 1.5f);
            } else {
                ImGui::InvisibleButton("##texPlaceholder", ImVec2(tileSize, tileSize));
                DrawAssetBadgeIcon(dl, p0, p1, rec.type);
            }
        } else {
            ImGui::InvisibleButton("##assetBtn", ImVec2(tileSize, tileSize));
            DrawAssetBadgeIcon(dl, p0, p1, rec.type);
        }

        if (ImGui::IsItemHovered()) {
            dl->AddRect(p0, p1, IM_COL32(255, 255, 255, 220), 5.0f, 0, 2.0f);
            ImGui::BeginTooltip();
            ImGui::Text("%s (%s)", rec.name.c_str(), AssetDatabase::GetAssetTypeLabel(rec.type));
            ImGui::TextDisabled("GUID: %s", rec.guid.c_str());
            ImGui::EndTooltip();

            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                if (rec.type == AssetType::Model) {
                    std::string err;
                    if (auto asset = state.assetDb->LoadModelAssetByGuid(rec.guid, err)) {
                        EntityId rootId = kInvalidEntity;
                        if (ModelLoader::InstantiateAsset(asset, scene, rootId)) {
                            state.selectedEntity = rootId;
                            state.modelError.clear();
                        }
                    } else {
                        state.modelError = err;
                    }
                } else if (rec.type == AssetType::Scene) {
                    const auto fullPath = state.assetDb->ResolvePath(rec.guid);
                    if (state.isDirty) {
                        state.pendingOpenScenePath = JsonUtil::PathToUtf8(fullPath);
                        state.pendingDiscardAction = EditorState::PendingDiscardAction::OpenScenePath;
                    } else {
                        std::string err;
                        if (!SceneSerializer::LoadScene(fullPath, scene, ctx, passes, state, err)) {
                            state.modelError = err;
                        } else {
                            state.modelError.clear();
                        }
                    }
                }
            }
        }

        if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
            ImGui::SetDragDropPayload("ASSET_GUID", rec.guid.c_str(), rec.guid.size() + 1);
            ImGui::Text("[%s] %s", AssetDatabase::GetAssetTypeLabel(rec.type), rec.name.c_str());
            ImGui::EndDragDropSource();
        }

        ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + tileSize);
        ImGui::TextUnformatted(rec.name.c_str());
        ImGui::PopTextWrapPos();

        ImGui::EndGroup();
        ImGui::PopID();
        advanceGrid();
    }

    ImGui::EndChild();
    ImGui::End();
}
