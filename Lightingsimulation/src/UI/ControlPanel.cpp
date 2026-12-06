#include "ControlPanel.h"
#include "../Core/PresetManager.h"
#include "../Graphics/RenderContext.h"
#include "../Scene/Scene.h"
#include "../Passes/ShadowPass.h"
#include "../Passes/GBufferPass.h"
#include "../Passes/SSAOPass.h"
#include "../Passes/LightingPass.h"
#include "../Passes/ForwardTransparentPass.h"
#include "../Passes/SSRPass.h"
#include "../Passes/VolumetricFogPass.h"
#include "../Passes/EdgeRimPass.h"
#include "../Passes/BloomPass.h"
#include "../Passes/ToneMapPass.h"
#include "../Passes/SMAAPass.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <algorithm>
#include <filesystem>
#include <string_view>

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
    if (ImGui::BeginTabBar("LightingControlTabs")) {
        if (ImGui::BeginTabItem("Lighting")) {
            if (ImGui::CollapsingHeader("IBL & Sun Light", ImGuiTreeNodeFlags_DefaultOpen)) {
                std::string envLabel = "Procedural Sky";
                if (!ctx.hdrEnvPath.empty()) {
                    const std::filesystem::path p(std::u8string_view(
                        reinterpret_cast<const char8_t*>(ctx.hdrEnvPath.data()), ctx.hdrEnvPath.size()));
                    const auto u8name = p.filename().u8string();
                    envLabel.assign(reinterpret_cast<const char*>(u8name.data()), u8name.size());
                }
                ImGui::Text("Env Map: %s", envLabel.c_str());

                if (passes.lighting && ImGui::Button("Load .hdr...")) {
                    wchar_t fileBuf[MAX_PATH] = {};
                    OPENFILENAMEW ofn{};
                    ofn.lStructSize = sizeof(ofn);
                    ofn.hwndOwner   = state.hwnd;
                    ofn.lpstrFilter = L"HDR Environment (*.hdr)\0*.hdr\0All Files (*.*)\0*.*\0";
                    ofn.lpstrFile   = fileBuf;
                    ofn.nMaxFile    = MAX_PATH;
                    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                    if (GetOpenFileNameW(&ofn)) {
                        const auto u8path = std::filesystem::path(fileBuf).u8string();
                        const std::string pathUtf8(reinterpret_cast<const char*>(u8path.data()), u8path.size());
                        if (passes.lighting->GetIBL().LoadFromHdr(ctx.device, ctx.context, pathUtf8)) {
                            ctx.hdrEnvPath = pathUtf8;
                        }
                    }
                }
                ImGui::SameLine();
                if (passes.lighting && ImGui::Button("Reset Sky")) {
                    if (passes.lighting->GetIBL().ResetToProcedural(ctx.device, ctx.context, ctx.lightDir)) {
                        ctx.hdrEnvPath.clear();
                    }
                }

                ImGui::SliderFloat("IBL Intensity", &ctx.iblIntensity, 0.0f, 3.0f);
                Tip("環境マップによる間接光と金属映り込みの強さ");
                ImGui::SliderAngle("IBL Rotation", &ctx.iblRotation, 0.0f, 360.0f);
                Tip("環境マップとスカイボックスの Y 軸回転");
                ImGui::Checkbox("Show Skybox", &ctx.drawSkybox);
                ImGui::SliderFloat("Exposure", &passes.toneMap->exposure, 0.1f, 4.0f);
                if (auto* sunLc = scene.GetLight(state.sunId)) {
                    ImGui::SliderFloat("Sun Yaw", &state.lightYaw, -XM_PI, XM_PI);
                    ImGui::SliderFloat("Sun Pitch", &state.lightPitch, 0.05f, XM_PIDIV2 - 0.05f);
                    ImGui::ColorEdit3("Sun Color", &sunLc->color.x);
                    ImGui::SliderFloat("Sun Intensity", &sunLc->intensity, 0.0f, 20.0f);
                }
            }

            if (ImGui::CollapsingHeader("Volumetric Fog / God Rays", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Checkbox("Enable Volumetric Fog", &ctx.fogEnabled);
                Tip("Sunの影付きゴッドレイ + Point/Spotライトの霧散乱（1/2解像度レイマーチング）");
                ImGui::SliderFloat("Fog Density", &ctx.fogDensity, 0.0f, 0.25f, "%.4f");
                ImGui::SliderFloat("Fog Scattering", &ctx.fogScattering, 0.0f, 4.0f);
                ImGui::SliderFloat("Anisotropy (G)", &ctx.fogAnisotropy, -0.85f, 0.90f);
                Tip("前方散乱の強さ（正の値ほど逆光でゴッドレイが強く輝く）");
                ImGui::SliderFloat("Height Falloff", &ctx.fogHeightFalloff, 0.0f, 1.0f);
                ImGui::SliderFloat("Base Height", &ctx.fogBaseHeight, -10.0f, 10.0f);
                ImGui::SliderFloat("Max Distance", &ctx.fogMaxDistance, 5.0f, 100.0f);
                ImGui::SliderInt("Ray March Steps", &ctx.fogSteps, 8, 64);
                ImGui::ColorEdit3("Ambient Fog Color", &ctx.fogColor.x);
            }

            if (ImGui::CollapsingHeader("Lighting Layers (ID 0..7)")) {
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
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("2.5D / Cel")) {
            if (ImGui::CollapsingHeader("2.5D Cel-Look Fusion", ImGuiTreeNodeFlags_DefaultOpen)) {
                if (ImGui::Button("Pure PBR"))  { ctx.toonBlend = 0.0f; }
                ImGui::SameLine();
                if (ImGui::Button("Half 2.5D")) { ctx.toonBlend = 0.5f; }
                ImGui::SameLine();
                if (ImGui::Button("Full 2.5D")) { ctx.toonBlend = 1.0f; }

                ImGui::SliderFloat("Toon Blend", &ctx.toonBlend, 0.0f, 1.0f);
                Tip("0.0: ガチPBR 〜 1.0: 2.5Dセルルックのブレンド率");
                ImGui::SliderFloat("Shadow Floor", &ctx.toonShadowFloor, 0.0f, 0.8f);
                Tip("2.5D時の影側の最低明るさ");
                ImGui::SliderFloat("Indirect Sat", &ctx.toonIndirectSat, 0.5f, 2.5f);
                Tip("2.5D時の間接光彩度ブースト");
                ImGui::ColorEdit3("Shadow Tint", &ctx.toonShadowTint.x);
                Tip("2.5D時の影側に乗せる色味");

                ImGui::Separator();
                static int curveTab = 0; // 0: Direct, 1: Indirect
                if (ImGui::RadioButton("Direct Curve", curveTab == 0)) { curveTab = 0; }
                ImGui::SameLine();
                if (ImGui::RadioButton("Indirect Curve", curveTab == 1)) { curveTab = 1; }
                if (curveTab == 1) {
                    ImGui::Checkbox("Enable Indirect Curve", &ctx.toonIndirectCurveEnabled);
                }

                ToonCurve& activeCurve = (curveTab == 0) ? ctx.toonDirectCurve : ctx.toonIndirectCurve;
                if (ImGui::Checkbox("Step Mode", &activeCurve.stepMode)) {
                    ctx.toonCurveDirty = true;
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Linear")) { activeCurve = ToonCurve::MakeLinear(); ctx.toonCurveDirty = true; }
                ImGui::SameLine();
                if (ImGui::SmallButton("2-Step")) { activeCurve = ToonCurve::MakeSteps(2); ctx.toonCurveDirty = true; }
                ImGui::SameLine();
                if (ImGui::SmallButton("3-Step")) { activeCurve = ToonCurve::MakeSteps(3); ctx.toonCurveDirty = true; }
                ImGui::SameLine();
                if (ImGui::SmallButton("4-Step")) { activeCurve = ToonCurve::MakeSteps(4); ctx.toonCurveDirty = true; }

                const float graphW = (std::max)(200.0f, ImGui::GetContentRegionAvail().x);
                constexpr float kBarH   = 14.0f;
                constexpr float kGraphH = 120.0f;
                ImDrawList* dl = ImGui::GetWindowDrawList();

                const ImVec2 barPos = ImGui::GetCursorScreenPos();
                constexpr int kBarSegs = 64;
                for (int i = 0; i < kBarSegs; ++i) {
                    const float t0 = static_cast<float>(i) / static_cast<float>(kBarSegs);
                    const float t1 = static_cast<float>(i + 1) / static_cast<float>(kBarSegs);
                    const float v  = std::clamp(activeCurve.Evaluate((t0 + t1) * 0.5f), 0.0f, 1.0f);
                    const uint8_t c = static_cast<uint8_t>(v * 255.0f);
                    dl->AddRectFilled(
                        ImVec2(barPos.x + t0 * graphW, barPos.y),
                        ImVec2(barPos.x + t1 * graphW, barPos.y + kBarH),
                        IM_COL32(c, c, c, 255)
                    );
                }
                dl->AddRect(barPos, ImVec2(barPos.x + graphW, barPos.y + kBarH), IM_COL32(120, 120, 130, 255));
                ImGui::Dummy(ImVec2(graphW, kBarH + 4.0f));

                const ImVec2 graphPos = ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton("##ToonCurveCanvas", ImVec2(graphW, kGraphH));
                const bool hovered = ImGui::IsItemHovered();

                dl->AddRectFilled(graphPos, ImVec2(graphPos.x + graphW, graphPos.y + kGraphH), IM_COL32(22, 24, 30, 255));
                for (int g = 1; g < 4; ++g) {
                    const float f = static_cast<float>(g) * 0.25f;
                    dl->AddLine(ImVec2(graphPos.x + f * graphW, graphPos.y), ImVec2(graphPos.x + f * graphW, graphPos.y + kGraphH), IM_COL32(55, 58, 68, 160));
                    dl->AddLine(ImVec2(graphPos.x, graphPos.y + f * kGraphH), ImVec2(graphPos.x + graphW, graphPos.y + f * kGraphH), IM_COL32(55, 58, 68, 160));
                }

                constexpr int kCurveSegs = 96;
                for (int i = 0; i < kCurveSegs; ++i) {
                    const float t0 = static_cast<float>(i) / static_cast<float>(kCurveSegs);
                    const float t1 = static_cast<float>(i + 1) / static_cast<float>(kCurveSegs);
                    const float y0 = std::clamp(activeCurve.Evaluate(t0), 0.0f, 1.0f);
                    const float y1 = std::clamp(activeCurve.Evaluate(t1), 0.0f, 1.0f);
                    dl->AddLine(
                        ImVec2(graphPos.x + t0 * graphW, graphPos.y + (1.0f - y0) * kGraphH),
                        ImVec2(graphPos.x + t1 * graphW, graphPos.y + (1.0f - y1) * kGraphH),
                        IM_COL32(110, 195, 255, 255), 2.0f
                    );
                }

                static int s_dragPointIdx = -1;
                static int s_dragTab      = -1;
                auto toScreen = [&](const ToonCurvePoint& pt) {
                    return ImVec2(graphPos.x + pt.x * graphW, graphPos.y + (1.0f - pt.y) * kGraphH);
                };

                if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    int hit = -1;
                    float bestDistSq = 10.0f * 10.0f;
                    for (int i = 0; i < static_cast<int>(activeCurve.points.size()); ++i) {
                        const ImVec2 sp = toScreen(activeCurve.points[i]);
                        const float dx = io.MousePos.x - sp.x;
                        const float dy = io.MousePos.y - sp.y;
                        if (dx * dx + dy * dy < bestDistSq) {
                            bestDistSq = dx * dx + dy * dy;
                            hit = i;
                        }
                    }
                    if (hit >= 0) {
                        s_dragPointIdx = hit;
                        s_dragTab      = curveTab;
                    } else {
                        const float nx = std::clamp((io.MousePos.x - graphPos.x) / graphW, 0.0f, 1.0f);
                        const float ny = std::clamp(1.0f - (io.MousePos.y - graphPos.y) / kGraphH, 0.0f, 1.0f);
                        activeCurve.points.push_back({ nx, ny });
                        std::sort(activeCurve.points.begin(), activeCurve.points.end(),
                            [](const ToonCurvePoint& a, const ToonCurvePoint& b) { return a.x < b.x; });
                        for (int i = 0; i < static_cast<int>(activeCurve.points.size()); ++i) {
                            if (std::abs(activeCurve.points[i].x - nx) < 1e-4f && std::abs(activeCurve.points[i].y - ny) < 1e-4f) {
                                s_dragPointIdx = i;
                                s_dragTab      = curveTab;
                                break;
                            }
                        }
                        ctx.toonCurveDirty = true;
                    }
                }
                if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                    s_dragPointIdx = -1;
                }
                if (s_dragPointIdx >= 0 && s_dragTab == curveTab && s_dragPointIdx < static_cast<int>(activeCurve.points.size()) && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    const float minX = (s_dragPointIdx > 0) ? (activeCurve.points[s_dragPointIdx - 1].x + 0.01f) : 0.0f;
                    const float maxX = (s_dragPointIdx + 1 < static_cast<int>(activeCurve.points.size())) ? (activeCurve.points[s_dragPointIdx + 1].x - 0.01f) : 1.0f;
                    activeCurve.points[s_dragPointIdx].x = std::clamp((io.MousePos.x - graphPos.x) / graphW, minX, maxX);
                    activeCurve.points[s_dragPointIdx].y = std::clamp(1.0f - (io.MousePos.y - graphPos.y) / kGraphH, 0.0f, 1.0f);
                    ctx.toonCurveDirty = true;
                }
                if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && activeCurve.points.size() > 2) {
                    for (int i = 0; i < static_cast<int>(activeCurve.points.size()); ++i) {
                        const ImVec2 sp = toScreen(activeCurve.points[i]);
                        const float dx = io.MousePos.x - sp.x;
                        const float dy = io.MousePos.y - sp.y;
                        if (dx * dx + dy * dy < 10.0f * 10.0f) {
                            activeCurve.points.erase(activeCurve.points.begin() + i);
                            ctx.toonCurveDirty = true;
                            break;
                        }
                    }
                }

                for (int i = 0; i < static_cast<int>(activeCurve.points.size()); ++i) {
                    const ImVec2 sp = toScreen(activeCurve.points[i]);
                    const bool isDragging = (s_dragPointIdx == i && s_dragTab == curveTab);
                    dl->AddCircleFilled(sp, isDragging ? 5.5f : 4.5f, isDragging ? IM_COL32(255, 220, 90, 255) : IM_COL32(240, 240, 245, 255));
                    dl->AddCircle(sp, isDragging ? 6.0f : 5.0f, IM_COL32(20, 20, 25, 255), 12, 1.5f);
                }
                dl->AddRect(graphPos, ImVec2(graphPos.x + graphW, graphPos.y + kGraphH), IM_COL32(120, 120, 130, 255));
                Tip("左ドラッグ: ポイント移動 / 空白クリック: 追加 / 右クリック: 削除");
            }

            if (ImGui::CollapsingHeader("World Style (Outline & Rim)", ImGuiTreeNodeFlags_DefaultOpen)) {
                if (ImGui::Checkbox("Enable Outline", &ctx.outlineEnabled) && ctx.outlineEnabled && passes.edgeRim) {
                    passes.edgeRim->enabled = true;
                }
                ImGui::SliderFloat("Outline Width (px)", &ctx.outlineThickness, 0.5f, 5.0f);
                ImGui::SliderFloat("Depth Threshold", &ctx.outlineDepthThreshold, 0.01f, 1.0f);
                ImGui::SliderFloat("Normal Threshold", &ctx.outlineNormalThreshold, 0.05f, 1.0f);
                ImGui::ColorEdit3("Outline Color", &ctx.outlineColor.x);
                ImGui::Separator();
                if (ImGui::Checkbox("Enable Screen Rim", &ctx.rimEnabled) && ctx.rimEnabled && passes.edgeRim) {
                    passes.edgeRim->enabled = true;
                }
                ImGui::SliderFloat("Rim Offset (px)", &ctx.rimOffsetPx, 1.0f, 10.0f);
                ImGui::SliderFloat("Rim Depth Thresh", &ctx.rimDepthThreshold, 0.01f, 1.0f);
                ImGui::SliderFloat("Rim Intensity", &ctx.rimIntensity, 0.0f, 10.0f);
                ImGui::ColorEdit3("Rim Color", &ctx.rimColor.x);
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Post & AA")) {
            if (ImGui::CollapsingHeader("Anti-Aliasing (SMAA)", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Checkbox("Enable SMAA", &ctx.smaaEnabled);
                Tip("3パス形態学的アンチエイリアシング (Edge -> Weight -> Blend)");
                ImGui::SliderFloat("Edge Threshold", &ctx.smaaThreshold, 0.02f, 0.30f, "%.3f");
                ImGui::SliderInt("Search Steps", &ctx.smaaMaxSearchSteps, 4, 32);
                const char* debugItems[] = { "Final (AA)", "Debug: Edges", "Debug: Weights" };
                ImGui::Combo("SMAA View", &ctx.smaaDebugView, debugItems, 3);
            }

            if (ImGui::CollapsingHeader("Shadow", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Checkbox("Enable Shadow", &passes.shadow->enabled);
                ImGui::Checkbox("PCF Soft Shadow (3x3)", &ctx.shadowPcf);
                ImGui::Checkbox("CSM (3 Cascades)", &ctx.csmEnabled);
                if (ctx.csmEnabled) {
                    ImGui::SameLine();
                    ImGui::Checkbox("Visualize Cascades", &ctx.csmVisualize);
                }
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
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("System")) {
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

            if (ImGui::CollapsingHeader("Camera", ImGuiTreeNodeFlags_DefaultOpen)) {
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
                ImGui::Checkbox("Debug Show UV", &ctx.debugShowUv);
                Tip("各ピクセルに届いているUV座標(R=U, G=V)を可視化します");
                ImGui::Checkbox("Frustum Culling", &ctx.frustumCullingEnabled);
                Tip("カメラ・各ライト視錐台の外にあるオブジェクト描画をスキップします");
                ImGui::TextDisabled("GBuffer: Drawn %u / Culled %u", ctx.gbufferDrawnCount, ctx.gbufferCulledCount);
                ImGui::TextDisabled("Shadow : Drawn %u / Culled %u", ctx.shadowDrawnCount, ctx.shadowCulledCount);
                ImGui::Checkbox("Clustered Shading", &ctx.clusteredShadingEnabled);
                Tip("Compute Shader で 16x9x24 クラスターにライトを振り分けます");
                if (ctx.clusteredShadingEnabled) {
                    ImGui::Checkbox("Cluster Heatmap", &ctx.clusterHeatmap);
                    Tip("クラスター内のライト数（青→緑→赤）を可視化します");
                }
            }

            if (ImGui::CollapsingHeader("GPU Profiler (ms)", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Text("Total GPU: %.3f ms", ctx.totalGpuMs);
                const float maxBarMs = (std::max)(ctx.totalGpuMs, 0.5f);
                for (const auto& t : ctx.gpuTimings) {
                    char overlay[48]{};
                    snprintf(overlay, sizeof(overlay), "%.3f ms", t.ms);
                    ImGui::Text("%-16s", t.name.c_str());
                    ImGui::SameLine(130.0f);
                    ImGui::ProgressBar(std::clamp(t.ms / maxBarMs, 0.0f, 1.0f), ImVec2(-1.0f, 0.0f), overlay);
                }
            }

            if (ImGui::CollapsingHeader("Shader Hot-Reload")) {
                std::vector<const ShaderHotReload*> shaders;
                for (const auto* s : passes.shadow->GetShaders())   shaders.push_back(s);
                for (const auto* s : passes.gbuffer->GetShaders())  shaders.push_back(s);
                for (const auto* s : passes.ssao->GetShaders())     shaders.push_back(s);
                for (const auto* s : passes.lighting->GetShaders()) shaders.push_back(s);
                if (passes.forwardTransparent) {
                    for (const auto* s : passes.forwardTransparent->GetShaders()) shaders.push_back(s);
                }
                if (passes.volumetricFog) {
                    for (const auto* s : passes.volumetricFog->GetShaders()) shaders.push_back(s);
                }
                if (passes.smaa) {
                    for (const auto* s : passes.smaa->GetShaders()) shaders.push_back(s);
                }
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
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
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
            { "Shadow Map",     ctx.shadowMap.GetPreviewSrv(),   DebugViewMode::ShadowMap, { 128.0f, 128.0f } },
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
