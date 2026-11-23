#include "ControlPanel.h"
#include "../Core/PresetManager.h"
#include "../Graphics/RenderContext.h"
#include "../Scene/Scene.h"
#include "../Passes/ShadowPass.h"
#include "../Passes/GBufferPass.h"
#include "../Passes/SSAOPass.h"
#include "../Passes/LightingPass.h"
#include "../Passes/SSRPass.h"
#include "../Passes/EdgeRimPass.h"
#include "../Passes/BloomPass.h"
#include "../Passes/ToneMapPass.h"
#include <algorithm>
#include <filesystem>

using namespace DirectX;

void ControlPanel::Draw(
    Scene& scene,
    RenderContext& ctx,
    EditorState& state,
    const PipelinePasses& passes,
    const ImGuiIO& io
) {
    auto Tip = [](const char* text) {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
            ImGui::SetTooltip("%s", text);
        }
    };

    auto syncFromFlags = [&](const PipelineFlags& f) {
        passes.shadow->enabled   = f.shadowEnabled;
        passes.ssao->enabled     = f.ssaoEnabled;
        passes.ssr->enabled      = f.ssrEnabled;
        passes.edgeRim->enabled  = f.edgeRimEnabled;
        passes.bloom->enabled    = f.bloomEnabled;
        passes.toneMap->exposure = f.exposure;

        if (auto* mr = scene.GetMeshRenderer(state.mainObjId)) {
            mr->albedo    = ctx.sphereAlbedo;
            mr->metallic  = ctx.sphereMetallic;
            mr->roughness = ctx.sphereRoughness;
        }
        if (auto* fl = scene.GetMeshRenderer(state.floorId)) {
            fl->roughness = ctx.planeRoughness;
        }
    };

    auto captureFlags = [&]() -> PipelineFlags {
        return {
            passes.shadow->enabled,
            passes.ssao->enabled,
            passes.ssr->enabled,
            passes.edgeRim->enabled,
            passes.bloom->enabled,
            passes.toneMap->exposure
        };
    };

    ImGui::Begin("Lighting Simulation");
    ImGui::Text("FPS: %.1f (%.3f ms)", io.Framerate, 1000.0f / (io.Framerate > 0.0f ? io.Framerate : 1.0f));
    ImGui::Text("GPU: %s", state.adapterName.c_str());

    ImGui::Checkbox("Buffer Preview", &state.showBufferPreview);
    ImGui::SameLine();
    ImGui::Checkbox("Hierarchy", &state.showHierarchy);
    ImGui::SameLine();
    ImGui::Checkbox("Inspector", &state.showInspector);
    ImGui::SameLine();
    ImGui::Checkbox("Project", &state.showProject);
    ImGui::Separator();

    if (ImGui::CollapsingHeader("Presets", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::Button("Bio7 PBR")) {
            PipelineFlags f = captureFlags();
            PresetManager::ApplyRealisticPBR(ctx, f);
            syncFromFlags(f);
            state.presetStatus = "Applied: Bio7 PBR";
        }
        Tip("低露出・深い影・濃いSSAO・強めのビネットによるリアル系PBR");
        ImGui::SameLine();
        if (ImGui::Button("2.5D Anime")) {
            PipelineFlags f = captureFlags();
            PresetManager::ApplyAnime25D(ctx, f);
            syncFromFlags(f);
            state.presetStatus = "Applied: 2.5D Anime";
        }
        Tip("Diffuse階調化・アウトライン・リムライト・影色ティントの2.5Dセルルック");
        ImGui::SameLine();
        if (ImGui::Button("Cyber Mirror")) {
            PipelineFlags f = captureFlags();
            PresetManager::ApplyCyberMirror(ctx, f);
            syncFromFlags(f);
            state.presetStatus = "Applied: Cyber Mirror";
        }
        Tip("高金属・SSR鏡面床・強Bloom・色収差のスタジオ表現");

        ImGui::InputText("Name", state.presetName, sizeof(state.presetName));
        if (ImGui::Button("Save Preset")) {
            const std::filesystem::path p = std::filesystem::path("presets") / (std::string(state.presetName) + ".cfg");
            if (PresetManager::SavePreset(p, ctx, captureFlags())) {
                state.presetFiles  = PresetManager::ListPresetFiles();
                state.presetStatus = "Saved: " + p.filename().string();
            } else {
                state.presetStatus = "Save failed";
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Refresh")) {
            state.presetFiles = PresetManager::ListPresetFiles();
        }

        if (!state.presetFiles.empty()) {
            state.selectedPreset = std::clamp(state.selectedPreset, 0, static_cast<int>(state.presetFiles.size()) - 1);
            if (ImGui::BeginCombo("Saved", state.presetFiles[state.selectedPreset].c_str())) {
                for (int i = 0; i < static_cast<int>(state.presetFiles.size()); ++i) {
                    if (ImGui::Selectable(state.presetFiles[i].c_str(), state.selectedPreset == i)) {
                        state.selectedPreset = i;
                    }
                }
                ImGui::EndCombo();
            }
            if (ImGui::Button("Load Preset")) {
                const std::filesystem::path p = std::filesystem::path("presets") / state.presetFiles[state.selectedPreset];
                PipelineFlags f = captureFlags();
                if (PresetManager::LoadPreset(p, ctx, f)) {
                    syncFromFlags(f);
                    state.presetStatus = "Loaded: " + state.presetFiles[state.selectedPreset];
                }
            }
        }
        if (!state.presetStatus.empty()) {
            ImGui::TextDisabled("%s", state.presetStatus.c_str());
        }
    }

    const char* viewItems[] = { "Final (ToneMapped)", "Albedo", "Normal", "Roughness", "Metallic", "Depth", "Shadow Map", "SSAO" };
    int viewIndex = static_cast<int>(ctx.debugView);
    if (ImGui::Combo("View Mode", &viewIndex, viewItems, IM_ARRAYSIZE(viewItems))) {
        ctx.debugView = static_cast<DebugViewMode>(viewIndex);
    }
    Tip("メイン画面に表示するバッファを切り替えます");

    ImGui::Checkbox("Debug Show UV", &ctx.debugShowUv);
    Tip("各ピクセルに届いているUV座標(R=U, G=V)を可視化します");

    if (ImGui::CollapsingHeader("Camera")) {
        ImGui::Text("L-Drag: Orbit | R/M-Drag: Pan | Wheel: Zoom");
        ImGui::Text("WASD / Q,E: Move (+Shift: Fast)");
        ImGui::Text("Pos: (%.2f, %.2f, %.2f)", ctx.cameraPos.x, ctx.cameraPos.y, ctx.cameraPos.z);
        ImGui::SliderFloat("Distance", &state.cameraDistance, 1.0f, 50.0f);
        if (ImGui::Button("Reset Camera")) {
            state.cameraTarget   = { 0.0f, 0.6f, 0.0f };
            state.cameraYaw      = 0.45f;
            state.cameraPitch    = 0.30f;
            state.cameraDistance = 6.0f;
        }
    }

    if (ImGui::CollapsingHeader("2.5D Cel-Look Fusion", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::Button("Pure PBR"))  { ctx.toonBlend = 0.0f; }
        ImGui::SameLine();
        if (ImGui::Button("Half 2.5D")) { ctx.toonBlend = 0.5f; }
        ImGui::SameLine();
        if (ImGui::Button("Full 2.5D")) { ctx.toonBlend = 1.0f; }

        ImGui::SliderFloat("Toon Blend", &ctx.toonBlend, 0.0f, 1.0f);
        Tip("0.0: ガチPBR 〜 1.0: 2.5Dセルルックのブレンド率");
        ImGui::SliderFloat("Threshold", &ctx.toonThreshold, 0.0f, 0.9f);
        Tip("明暗が分かれる境界のしきい値");
        ImGui::SliderFloat("Softness", &ctx.toonSoftness, 0.005f, 0.3f);
        Tip("明暗境界のボケ幅");
        ImGui::SliderFloat("Shadow Floor", &ctx.toonShadowFloor, 0.0f, 0.8f);
        Tip("2.5D時の影側の最低明るさ");
        ImGui::SliderFloat("Indirect Sat", &ctx.toonIndirectSat, 0.5f, 2.5f);
        Tip("2.5D時の間接光彩度ブースト");
        ImGui::ColorEdit3("Shadow Tint", &ctx.toonShadowTint.x);
        Tip("2.5D時の影側に乗せる色味");
    }

    if (ImGui::CollapsingHeader("Lighting Layers (ID 0..7)", ImGuiTreeNodeFlags_DefaultOpen)) {
        static int  selectedLayer = 1;
        static bool followSelectedEntity = true;
        ImGui::Checkbox("Follow Selected Object", &followSelectedEntity);
        if (followSelectedEntity && scene.IsValid(state.selectedEntity)) {
            if (const auto* selMr = scene.GetMeshRenderer(state.selectedEntity)) {
                selectedLayer = static_cast<int>((std::min)(selMr->lightingId, static_cast<uint32_t>(RenderContext::kMaxLightingLayers - 1)));
            }
        }

        selectedLayer = std::clamp(selectedLayer, 0, static_cast<int>(RenderContext::kMaxLightingLayers) - 1);
        const std::string previewLabel = std::to_string(selectedLayer) + ": " + ctx.lightingLayers[selectedLayer].name;
        if (ImGui::BeginCombo("Edit Layer", previewLabel.c_str())) {
            for (int i = 0; i < static_cast<int>(RenderContext::kMaxLightingLayers); ++i) {
                const std::string itemLabel = std::to_string(i) + ": " + ctx.lightingLayers[i].name;
                if (ImGui::Selectable(itemLabel.c_str(), selectedLayer == i)) {
                    selectedLayer = i;
                }
            }
            ImGui::EndCombo();
        }

        auto& layer = ctx.lightingLayers[selectedLayer];
        char layerNameBuf[64]{};
        strncpy_s(layerNameBuf, sizeof(layerNameBuf), layer.name.c_str(), _TRUNCATE);
        if (ImGui::InputText("Layer Name", layerNameBuf, sizeof(layerNameBuf))) {
            layer.name = layerNameBuf;
        }
        ImGui::SliderFloat("Direct Scale", &layer.directScale, 0.0f, 3.0f);
        Tip("このレイヤーが受ける直接光の強さ倍率");
        ImGui::SliderFloat("IBL Scale", &layer.iblScale, 0.0f, 3.0f);
        Tip("このレイヤーが受ける間接光 (IBL) の強さ倍率");
        ImGui::SliderFloat("Shadow Strength", &layer.shadowStrength, 0.0f, 1.0f);
        Tip("0 にするとこのレイヤーに落ちるシャドウを軽減・無効化します");
        ImGui::SliderFloat("Pitch Scale (2.5D)", &layer.pitchScale, 0.0f, 1.0f);
        Tip("2.5D トゥーン時のライト仰角補正");
        ImGui::ColorEdit3("Layer Tint", &layer.tintColor.x);
        Tip("このレイヤーのライティング結果に掛ける色味補正");

        if (ImGui::Button("Reset Layer")) {
            layer.directScale    = 1.0f;
            layer.iblScale       = 1.0f;
            layer.shadowStrength = 1.0f;
            layer.pitchScale     = (selectedLayer == 1 || selectedLayer == 2 || selectedLayer == 3) ? 0.35f : 1.0f;
            layer.tintColor      = { 1.0f, 1.0f, 1.0f };
        }
    }

    if (ImGui::CollapsingHeader("IBL & Sun Light", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::SliderFloat("IBL Intensity", &ctx.iblIntensity, 0.0f, 3.0f);
        Tip("環境マップによる間接光と金属映り込みの強さ");
        ImGui::Checkbox("Show Skybox", &ctx.drawSkybox);
        ImGui::SliderFloat("Exposure", &passes.toneMap->exposure, 0.1f, 4.0f);
        if (auto* sunLc = scene.GetLight(state.sunId)) {
            ImGui::SliderFloat("Sun Yaw", &state.lightYaw, -XM_PI, XM_PI);
            ImGui::SliderFloat("Sun Pitch", &state.lightPitch, 0.05f, XM_PIDIV2 - 0.05f);
            ImGui::ColorEdit3("Sun Color", &sunLc->color.x);
            ImGui::SliderFloat("Sun Intensity", &sunLc->intensity, 0.0f, 20.0f);
        }
    }

    if (ImGui::CollapsingHeader("Shadow")) {
        ImGui::Checkbox("Enable Shadow", &passes.shadow->enabled);
        ImGui::Checkbox("PCF Soft Shadow (3x3)", &ctx.shadowPcf);
        ImGui::SliderFloat("Depth Bias", &ctx.shadowBias, 0.0f, 0.01f, "%.5f");
        ImGui::SliderFloat("Normal Bias", &ctx.shadowNormalBias, 0.0f, 0.1f, "%.4f");
    }

    if (ImGui::CollapsingHeader("SSAO")) {
        ImGui::Checkbox("Enable SSAO", &passes.ssao->enabled);
        ImGui::SliderFloat("Radius", &ctx.ssaoRadius, 0.05f, 2.0f);
        ImGui::SliderFloat("Bias", &ctx.ssaoBias, 0.001f, 0.1f, "%.4f");
        ImGui::SliderFloat("Power", &ctx.ssaoPower, 0.5f, 4.0f);
    }

    if (ImGui::CollapsingHeader("SSR (Screen-Space Reflections)")) {
        ImGui::Checkbox("Enable SSR", &passes.ssr->enabled);
        ImGui::SliderFloat("SSR Intensity", &ctx.ssrIntensity, 0.0f, 2.0f);
        ImGui::SliderFloat("Max Roughness", &ctx.ssrMaxRoughness, 0.05f, 1.0f);
        ImGui::SliderFloat("Max Distance", &ctx.ssrMaxDistance, 1.0f, 20.0f);
        ImGui::SliderFloat("Step Size", &ctx.ssrStepSize, 0.03f, 0.5f);
        ImGui::SliderFloat("Thickness", &ctx.ssrThickness, 0.05f, 1.0f);
    }

    if (ImGui::CollapsingHeader("World Style (Outline & Rim)")) {
        ImGui::Checkbox("Enable Outline", &ctx.outlineEnabled);
        ImGui::SliderFloat("Outline Width (px)", &ctx.outlineThickness, 0.5f, 5.0f);
        ImGui::SliderFloat("Depth Threshold", &ctx.outlineDepthThreshold, 0.01f, 1.0f);
        ImGui::SliderFloat("Normal Threshold", &ctx.outlineNormalThreshold, 0.05f, 1.0f);
        ImGui::ColorEdit3("Outline Color", &ctx.outlineColor.x);
        ImGui::Separator();
        ImGui::Checkbox("Enable Screen Rim", &ctx.rimEnabled);
        ImGui::SliderFloat("Rim Offset (px)", &ctx.rimOffsetPx, 1.0f, 10.0f);
        ImGui::SliderFloat("Rim Depth Thresh", &ctx.rimDepthThreshold, 0.01f, 1.0f);
        ImGui::SliderFloat("Rim Intensity", &ctx.rimIntensity, 0.0f, 10.0f);
        ImGui::ColorEdit3("Rim Color", &ctx.rimColor.x);
    }

    if (ImGui::CollapsingHeader("Bloom & Diffusion")) {
        ImGui::Checkbox("Enable Bloom/Diff", &passes.bloom->enabled);
        ImGui::SliderFloat("Bloom Threshold", &ctx.bloomThreshold, 0.0f, 5.0f);
        ImGui::SliderFloat("Bloom Intensity", &ctx.bloomIntensity, 0.0f, 3.0f);
        ImGui::SliderFloat("Diffusion", &ctx.diffusionIntensity, 0.0f, 1.0f);
    }

    if (ImGui::CollapsingHeader("Color Grading & Lens")) {
        ImGui::SliderFloat("Contrast", &ctx.gradeContrast, 0.5f, 1.8f);
        ImGui::SliderFloat("Saturation", &ctx.gradeSaturation, 0.0f, 2.0f);
        ImGui::ColorEdit3("Color Tint", &ctx.gradeTint.x);
        ImGui::SliderFloat("Vignette", &ctx.vignetteIntensity, 0.0f, 1.0f);
        ImGui::SliderFloat("Chromatic Aberr", &ctx.chromaticAberration, 0.0f, 0.02f, "%.4f");
    }

    if (ImGui::CollapsingHeader("Shader Hot-Reload")) {
        std::vector<const ShaderHotReload*> shaders;
        for (const auto* s : passes.shadow->GetShaders())   shaders.push_back(s);
        for (const auto* s : passes.gbuffer->GetShaders())  shaders.push_back(s);
        for (const auto* s : passes.ssao->GetShaders())     shaders.push_back(s);
        for (const auto* s : passes.lighting->GetShaders()) shaders.push_back(s);
        for (const auto* s : passes.ssr->GetShaders())      shaders.push_back(s);
        for (const auto* s : passes.edgeRim->GetShaders())  shaders.push_back(s);
        for (const auto* s : passes.bloom->GetShaders())    shaders.push_back(s);
        for (const auto* s : passes.toneMap->GetShaders())  shaders.push_back(s);

        for (const auto* shader : shaders) {
            if (shader->HasError()) {
                ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "[ERR] %s", shader->GetLabel().c_str());
                ImGui::TextWrapped("%s", shader->GetLastError().c_str());
            } else {
                ImGui::TextColored(
                    ImVec4(0.4f, 0.9f, 0.5f, 1.0f),
                    "[OK] %s (reloads: %u)",
                    shader->GetLabel().c_str(),
                    shader->GetReloadCount()
                );
            }
        }
    }
    ImGui::End();

    // 中間テクスチャ サムネイルプレビューウィンドウ
    if (state.showBufferPreview) {
        ImGui::Begin("Buffer Preview", &state.showBufferPreview);
        ImGui::TextDisabled("クリックで View Mode を切替");
        struct PreviewItem {
            const char*               label;
            ID3D11ShaderResourceView* srv;
            DebugViewMode             mode;
            ImVec2                    size;
        };
        const PreviewItem items[] = {
            { "Albedo (RT0)",   ctx.rt0AlbedoMetallic.GetSrv(),  DebugViewMode::Albedo,    { 176.0f, 99.0f } },
            { "Normal (RT1)",   ctx.rt1NormalRoughness.GetSrv(), DebugViewMode::Normal,    { 176.0f, 99.0f } },
            { "Depth",          ctx.depth.GetSrv(),              DebugViewMode::Depth,     { 176.0f, 99.0f } },
            { "Shadow Map",     ctx.shadowMap.GetSrv(),          DebugViewMode::ShadowMap, { 128.0f, 128.0f } },
            { "SSAO",           ctx.ssaoBlurred.GetSrv(),        DebugViewMode::SSAO,      { 176.0f, 99.0f } },
            { "HDR Buffer",     ctx.GetCurrentHDR().GetSrv(),    DebugViewMode::Final,     { 176.0f, 99.0f } },
            { "Bloom (1/4)",    ctx.bloomQuarterA.GetSrv(),      DebugViewMode::Final,     { 176.0f, 99.0f } },
        };

        for (int i = 0; i < IM_ARRAYSIZE(items); ++i) {
            if (!items[i].srv) {
                continue;
            }
            if (i % 2 == 1) {
                ImGui::SameLine();
            }
            ImGui::BeginGroup();
            ImGui::Text("%s", items[i].label);
            ImGui::PushID(i);
            if (ImGui::ImageButton("##preview", reinterpret_cast<ImTextureID>(items[i].srv), items[i].size)) {
                ctx.debugView = items[i].mode;
            }
            ImGui::PopID();
            ImGui::EndGroup();
        }
        ImGui::End();
    }
}
