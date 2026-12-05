#pragma once

#include <windows.h>
#include <d3d11.h>
#include <DirectXMath.h>
#include <string>
#include <vector>
#include "imgui.h"
#include "ImGuizmo.h"
#include "../Scene/Components.h"

class Mesh;
class AssetDatabase;
class ShadowPass;
class GBufferPass;
class SSAOPass;
class LightingPass;
class ForwardTransparentPass;
class SSRPass;
class VolumetricFogPass;
class EdgeRimPass;
class BloomPass;
class ToneMapPass;
class SMAAPass;

/// UI パネル間で共有するエディタ状態。
struct EditorState {
    HWND                 hwnd    = nullptr;
    ID3D11Device*        device     = nullptr;
    ID3D11DeviceContext* context    = nullptr;
    AssetDatabase*       assetDb    = nullptr;
    const Mesh*          sphereMesh      = nullptr;
    const Mesh*          planeMesh       = nullptr;
    const Mesh*          cubeMesh        = nullptr;
    const Mesh*          tetraMesh       = nullptr;
    const Mesh*          capsuleMesh     = nullptr;
    const Mesh*          cylinderMesh    = nullptr;
    const Mesh*          coneMesh        = nullptr;
    const Mesh*          torusMesh       = nullptr;

    EntityId floorId        = kInvalidEntity;
    EntityId mainObjId      = kInvalidEntity;
    EntityId sunId          = kInvalidEntity;
    EntityId selectedEntity = kInvalidEntity;

    std::string adapterName;
    std::string modelError;

    // Gizmo 状態
    bool                enableGizmo = true;
    ImGuizmo::OPERATION gizmoOp     = ImGuizmo::TRANSLATE;
    ImGuizmo::MODE      gizmoMode   = ImGuizmo::LOCAL;

    // ウィンドウ表示フラグ
    bool showBufferPreview = true;
    bool showHierarchy     = true;
    bool showInspector     = true;
    bool showProject       = true;
    bool showLightGizmos   = true;

    // カメラ & 太陽光角度
    DirectX::XMFLOAT3 cameraTarget{ 0.0f, 0.6f, 0.0f };
    float             cameraYaw      = 0.45f;
    float             cameraPitch    = 0.30f;
    float             cameraDistance = 6.0f;
    float             lightYaw       = -0.6f;
    float             lightPitch     = 0.7f;

    // プリセット・シーン管理
    char                     presetName[64] = "custom1";
    std::vector<std::string> presetFiles;
    int                      selectedPreset = 0;
    std::string              presetStatus;
    std::string              currentSceneGuid;
    std::string              currentScenePath;
    std::string              currentSceneName = "default";
    bool                     resetUndoHistory = false;
    bool                     markSavedSnapshot = false;
    bool                     isDirty = false;

    enum class PendingDiscardAction {
        None = 0,
        ExitApp,
        OpenSceneDialog,
        OpenScenePath,
    };
    PendingDiscardAction     pendingDiscardAction = PendingDiscardAction::None;
    std::string              pendingOpenScenePath;
};

/// パス一覧への参照まとめ（ControlPanel 用）。
struct PipelinePasses {
    ShadowPass*   shadow   = nullptr;
    GBufferPass*  gbuffer  = nullptr;
    SSAOPass*     ssao     = nullptr;
    LightingPass*           lighting           = nullptr;
    ForwardTransparentPass* forwardTransparent = nullptr;
    SSRPass*                ssr                = nullptr;
    VolumetricFogPass* volumetricFog = nullptr;
    EdgeRimPass*       edgeRim       = nullptr;
    BloomPass*    bloom    = nullptr;
    ToneMapPass*  toneMap  = nullptr;
    SMAAPass*     smaa     = nullptr;
};
