#pragma once

#include "EditorState.h"

class Scene;
struct RenderContext;

/// ライティング・ポストプロセス・プリセット・Buffer Preview を描画するコントロールパネル。
class ControlPanel {
public:
    static void Draw(
        Scene& scene,
        RenderContext& ctx,
        EditorState& state,
        const PipelinePasses& passes,
        const ImGuiIO& io
    );
};
