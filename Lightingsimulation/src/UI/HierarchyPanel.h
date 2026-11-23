#pragma once

#include "EditorState.h"

class Scene;

/// シーン内の階層ツリー表示・追加・複製・削除・D&D 親子付け替えを行うパネル。
class HierarchyPanel {
public:
    static void Draw(Scene& scene, EditorState& state);
};
