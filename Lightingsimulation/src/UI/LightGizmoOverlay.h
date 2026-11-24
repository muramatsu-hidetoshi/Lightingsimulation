#pragma once

#include "EditorState.h"

class Scene;
struct RenderContext;

/// 3D ビューポート上に各ライトの位置・向き・形状（Area/Tube/Spot/Projector 等）をワイヤーフレーム描画し、クリック選択を提供する。
class LightGizmoOverlay {
public:
    static bool Draw(
        const Scene& scene,
        const RenderContext& ctx,
        EditorState& state,
        const ImGuiIO& io
    );
};
