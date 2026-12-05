#pragma once

#include <filesystem>
#include <string>
#include <nlohmann/json.hpp>

class Scene;
struct RenderContext;
struct EditorState;
struct PipelinePasses;

/// シーン全体（階層・コンポーネント・マテリアル・カメラ・描画設定）を JSON で保存・復元するクラス。
class SceneSerializer {
public:
    static bool SaveScene(
        const std::filesystem::path& filePath,
        const Scene& scene,
        const RenderContext& ctx,
        const PipelinePasses& passes,
        EditorState& state,
        std::string& outError
    );

    static bool LoadScene(
        const std::filesystem::path& filePath,
        Scene& scene,
        RenderContext& ctx,
        const PipelinePasses& passes,
        EditorState& state,
        std::string& outError
    );

    static nlohmann::json BuildSceneJson(
        const Scene& scene,
        const RenderContext& ctx,
        const PipelinePasses& passes,
        const EditorState& state,
        bool forUndoSnapshot = false
    );

    static bool ApplySceneJson(
        const nlohmann::json& root,
        Scene& scene,
        RenderContext& ctx,
        const PipelinePasses& passes,
        EditorState& state,
        bool isUndoRedo = false
    );

    /// 直前に開いていたシーン (GUID / パス) を設定ファイルへ保存・復元する。
    static bool SaveEditorSettings(
        const std::filesystem::path& settingsPath,
        const EditorState& state
    );

    static bool LoadLastSceneOnStartup(
        const std::filesystem::path& settingsPath,
        Scene& scene,
        RenderContext& ctx,
        const PipelinePasses& passes,
        EditorState& state
    );
};
