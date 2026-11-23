#pragma once

#include "EditorState.h"

class Scene;
struct RenderContext;

/// assets/ フォルダ内のアセットを GUID 管理・表示・配置する Project ウィンドウ。
class ProjectPanel {
public:
    static void Draw(
        Scene& scene,
        RenderContext& ctx,
        EditorState& state,
        const PipelinePasses& passes
    );
};
