#pragma once

#include <filesystem>
#include <string>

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
        const EditorState& state,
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
};
