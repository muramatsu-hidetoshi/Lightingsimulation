#pragma once

#include "EditorState.h"

class Scene;

/// 選択中 Entity の名前・Transform・MeshRenderer・LightComponent を編集する独立パネル。
class InspectorPanel {
public:
    static void Draw(Scene& scene, EditorState& state);
};
