#include <windows.h>
#include <commdlg.h>
#include <d3d11.h>
#include <dxgi.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"

#include "Core/PresetManager.h"
#include "Graphics/RenderContext.h"
#include "Graphics/Mesh.h"
#include "Graphics/ModelLoader.h"
#include "Scene/Scene.h"
#include "Passes/ShadowPass.h"
#include "Passes/GBufferPass.h"
#include "Passes/SSAOPass.h"
#include "Passes/LightingPass.h"
#include "Passes/SSRPass.h"
#include "Passes/EdgeRimPass.h"
#include "Passes/BloomPass.h"
#include "Passes/ToneMapPass.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "comdlg32.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

using namespace DirectX;
using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kWindowClassName[] = L"LightingSimulationWindowClass";
constexpr wchar_t kWindowTitle[]     = L"Lighting Simulation (DX11)";
constexpr UINT    kInitialWidth      = 1280;
constexpr UINT    kInitialHeight     = 720;

struct Dx11State {
    ComPtr<ID3D11Device>           device;
    ComPtr<ID3D11DeviceContext>    context;
    ComPtr<IDXGISwapChain>         swapChain;
    ComPtr<ID3D11RenderTargetView> backBufferRtv;
};

Dx11State     g_dx11;
RenderContext g_renderCtx;

/// バックバッファから RenderTargetView を生成する。
bool CreateBackBufferRtv(Dx11State& state) {
    ComPtr<ID3D11Texture2D> backBuffer;
    HRESULT hr = state.swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
    if (FAILED(hr)) {
        return false;
    }
    hr = state.device->CreateRenderTargetView(backBuffer.Get(), nullptr, &state.backBufferRtv);
    return SUCCEEDED(hr);
}

/// ウィンドウリサイズ時にスワップチェーンと RTV / G-Buffer を再構築する。
void ResizeSwapChain(Dx11State& state, RenderContext& renderCtx, UINT width, UINT height) {
    if (!state.swapChain || width == 0 || height == 0) {
        return;
    }
    state.context->OMSetRenderTargets(0, nullptr, nullptr);
    state.backBufferRtv.Reset();

    if (SUCCEEDED(state.swapChain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0))) {
        CreateBackBufferRtv(state);
        renderCtx.backBufferRtv = state.backBufferRtv.Get();
        renderCtx.ResizeTargets(width, height);
    }
}

/// DirectX 11 デバイス・スワップチェーンを初期化する。
bool InitializeDx11(HWND hwnd, UINT width, UINT height, Dx11State& state) {
    DXGI_SWAP_CHAIN_DESC scDesc{};
    scDesc.BufferCount                        = 2;
    scDesc.BufferDesc.Width                   = width;
    scDesc.BufferDesc.Height                  = height;
    scDesc.BufferDesc.Format                  = DXGI_FORMAT_R8G8B8A8_UNORM;
    scDesc.BufferDesc.RefreshRate.Numerator   = 120;
    scDesc.BufferDesc.RefreshRate.Denominator = 1;
    scDesc.BufferUsage                        = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scDesc.OutputWindow                       = hwnd;
    scDesc.SampleDesc.Count                   = 1;
    scDesc.Windowed                           = TRUE;
    scDesc.SwapEffect                         = DXGI_SWAP_EFFECT_DISCARD;

    UINT createFlags = 0;
#if defined(_DEBUG)
    createFlags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    constexpr D3D_FEATURE_LEVEL featureLevels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
    };

    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        createFlags,
        featureLevels,
        _countof(featureLevels),
        D3D11_SDK_VERSION,
        &scDesc,
        &state.swapChain,
        &state.device,
        nullptr,
        &state.context
    );
    if (FAILED(hr)) {
        return false;
    }

    return CreateBackBufferRtv(state);
}

void UpdateCamera(RenderContext& ctx, const XMFLOAT3& target, float yaw, float pitch, float distance) {
    const float cosPitch = std::cos(pitch);
    const XMFLOAT3 eye{
        target.x + distance * cosPitch * std::sin(yaw),
        target.y + distance * std::sin(pitch),
        target.z - distance * cosPitch * std::cos(yaw)
    };
    const XMVECTOR eyeVec    = XMLoadFloat3(&eye);
    const XMVECTOR targetVec = XMLoadFloat3(&target);
    const XMVECTOR upVec     = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);

    const float aspect = (ctx.height > 0)
        ? static_cast<float>(ctx.width) / static_cast<float>(ctx.height)
        : 16.0f / 9.0f;

    const XMMATRIX view     = XMMatrixLookAtLH(eyeVec, targetVec, upVec);
    const XMMATRIX proj     = XMMatrixPerspectiveFovLH(XMConvertToRadians(45.0f), aspect, 0.1f, 100.0f);
    const XMMATRIX viewProj = XMMatrixMultiply(view, proj);
    const XMMATRIX invVp    = XMMatrixInverse(nullptr, viewProj);

    ctx.cameraPos = eye;
    XMStoreFloat4x4(&ctx.view, view);
    XMStoreFloat4x4(&ctx.proj, proj);
    XMStoreFloat4x4(&ctx.viewProj, viewProj);
    XMStoreFloat4x4(&ctx.invViewProj, invVp);
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) {
        return true;
    }

    switch (msg) {
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) {
            ResizeSwapChain(g_dx11, g_renderCtx, LOWORD(lParam), HIWORD(lParam));
        }
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WindowProc;
    wc.hInstance     = hInstance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kWindowClassName;
    if (!RegisterClassExW(&wc)) {
        return -1;
    }

    RECT rect{ 0, 0, static_cast<LONG>(kInitialWidth), static_cast<LONG>(kInitialHeight) };
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);

    HWND hwnd = CreateWindowExW(
        0,
        kWindowClassName,
        kWindowTitle,
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        rect.right - rect.left,
        rect.bottom - rect.top,
        nullptr,
        nullptr,
        hInstance,
        nullptr
    );
    if (!hwnd) {
        return -1;
    }

    if (!InitializeDx11(hwnd, kInitialWidth, kInitialHeight, g_dx11)) {
        MessageBoxW(hwnd, L"DirectX 11 の初期化に失敗しました。", L"Error", MB_OK | MB_ICONERROR);
        return -1;
    }

    g_renderCtx.device        = g_dx11.device.Get();
    g_renderCtx.context       = g_dx11.context.Get();
    g_renderCtx.backBufferRtv = g_dx11.backBufferRtv.Get();
    if (!g_renderCtx.ResizeTargets(kInitialWidth, kInitialHeight) ||
        !g_renderCtx.InitializeShadowMap(2048)) {
        MessageBoxW(hwnd, L"レンダーターゲットの初期化に失敗しました。", L"Error", MB_OK | MB_ICONERROR);
        return -1;
    }

    Mesh sphereMesh = Mesh::CreateSphere(g_dx11.device.Get(), 0.6f, 48, 24);
    Mesh planeMesh  = Mesh::CreatePlane(g_dx11.device.Get(), 16.0f, 16.0f);
    Mesh customMesh;
    if (!sphereMesh.IsValid() || !planeMesh.IsValid()) {
        MessageBoxW(hwnd, L"メッシュの初期化に失敗しました。", L"Error", MB_OK | MB_ICONERROR);
        return -1;
    }
    g_renderCtx.sphereMesh = &sphereMesh;
    g_renderCtx.planeMesh  = &planeMesh;
    g_renderCtx.customMesh = &customMesh;

    ShadowPass   shadowPass;
    GBufferPass  gbufferPass;
    SSAOPass     ssaoPass;
    LightingPass lightingPass;
    SSRPass      ssrPass;
    EdgeRimPass  edgeRimPass;
    BloomPass    bloomPass;
    ToneMapPass  toneMapPass;
    if (!shadowPass.Initialize(g_dx11.device.Get()) ||
        !gbufferPass.Initialize(g_dx11.device.Get()) ||
        !ssaoPass.Initialize(g_dx11.device.Get()) ||
        !lightingPass.Initialize(g_dx11.device.Get(), g_dx11.context.Get()) ||
        !ssrPass.Initialize(g_dx11.device.Get()) ||
        !edgeRimPass.Initialize(g_dx11.device.Get()) ||
        !bloomPass.Initialize(g_dx11.device.Get()) ||
        !toneMapPass.Initialize(g_dx11.device.Get())) {
        MessageBoxW(hwnd, L"レンダリングパスの初期化に失敗しました。", L"Error", MB_OK | MB_ICONERROR);
        return -1;
    }

    // ImGui 初期化
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    ImGui::StyleColorsDark();

    // 日本語フォント読込（ツールチップ等の文字化け防止）
    const char* fontPaths[] = {
        "C:\\Windows\\Fonts\\meiryo.ttc",
        "C:\\Windows\\Fonts\\YuGothM.ttc",
        "C:\\Windows\\Fonts\\msgothic.ttc"
    };
    for (const char* fp : fontPaths) {
        if (std::filesystem::exists(fp)) {
            io.Fonts->AddFontFromFileTTF(fp, 16.0f, nullptr, io.Fonts->GetGlyphRangesJapanese());
            break;
        }
    }

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_dx11.device.Get(), g_dx11.context.Get());

    ShowWindow(hwnd, nCmdShow);

    char                     presetName[64] = "custom1";
    std::vector<std::string> presetFiles    = PresetManager::ListPresetFiles();
    int                      selectedPreset = 0;
    std::string              presetStatus;
    std::string              loadedModelName = "(Sphere)";
    std::string              modelError;
    bool                     showBufferPreview = true;
    bool                     showHierarchy     = true;

    XMFLOAT3 cameraTarget{ 0.0f, 0.6f, 0.0f };
    float    cameraYaw      = 0.45f;
    float    cameraPitch    = 0.30f;
    float    cameraDistance = 6.0f;
    float    lightYaw       = -0.6f;
    float    lightPitch     = 0.7f;

    // ミニ ECS シーンの構築
    Scene g_scene;
    g_renderCtx.scene = &g_scene;

    const EntityId floorId = g_scene.CreateEntity("Floor");
    {
        MeshRendererComponent mr{};
        mr.mesh        = &planeMesh;
        mr.albedo      = { 0.45f, 0.45f, 0.48f };
        mr.metallic    = 0.0f;
        mr.roughness   = g_renderCtx.planeRoughness;
        mr.materialId  = 0;
        mr.lightingId  = 0;
        mr.outlineMask = 0;
        mr.useChecker  = true;
        mr.useTextures = false;
        g_scene.AddMeshRenderer(floorId, mr);
    }

    const EntityId mainObjId = g_scene.CreateEntity("MainObject");
    {
        g_scene.SetPosition(mainObjId, { 0.0f, 0.6f, 0.0f });
        MeshRendererComponent mr{};
        mr.mesh        = &sphereMesh;
        mr.albedo      = g_renderCtx.sphereAlbedo;
        mr.metallic    = g_renderCtx.sphereMetallic;
        mr.roughness   = g_renderCtx.sphereRoughness;
        mr.materialId  = 1;
        mr.lightingId  = 1;
        mr.outlineMask = 1;
        mr.useTextures = true;
        g_scene.AddMeshRenderer(mainObjId, mr);
    }

    const EntityId sunId = g_scene.CreateEntity("SunLight");
    {
        LightComponent lc{};
        lc.type        = LightType::Directional;
        lc.color       = { 1.0f, 0.96f, 0.90f };
        lc.intensity   = 2.8f;
        lc.shadowIndex = 0;
        g_scene.AddLight(sunId, lc);
    }

    {
        const EntityId ptId = g_scene.CreateEntity("WarmPointLight");
        g_scene.SetPosition(ptId, { -1.8f, 1.3f, -1.2f });
        LightComponent lc{};
        lc.type      = LightType::Point;
        lc.color     = { 1.0f, 0.55f, 0.25f };
        lc.intensity = 6.0f;
        lc.range     = 8.0f;
        g_scene.AddLight(ptId, lc);
    }

    {
        const EntityId spId = g_scene.CreateEntity("CoolSpotLight");
        g_scene.SetPosition(spId, { 2.0f, 2.5f, 1.8f });
        g_scene.SetRotationEulerDeg(spId, { 35.0f, -135.0f, 0.0f });
        LightComponent lc{};
        lc.type      = LightType::Spot;
        lc.color     = { 0.35f, 0.75f, 1.0f };
        lc.intensity = 10.0f;
        lc.range     = 12.0f;
        lc.innerDeg  = 18.0f;
        lc.outerDeg  = 32.0f;
        g_scene.AddLight(spId, lc);
    }

    EntityId selectedEntity = mainObjId;

    MSG msg{};
    while (msg.message != WM_QUIT) {
        if (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            continue;
        }

        // シェーダーのホットリロード確認
        shadowPass.UpdateShaders(g_dx11.device.Get());
        gbufferPass.UpdateShaders(g_dx11.device.Get());
        ssaoPass.UpdateShaders(g_dx11.device.Get());
        lightingPass.UpdateShaders(g_dx11.device.Get());
        ssrPass.UpdateShaders(g_dx11.device.Get());
        edgeRimPass.UpdateShaders(g_dx11.device.Get());
        bloomPass.UpdateShaders(g_dx11.device.Get());
        toneMapPass.UpdateShaders(g_dx11.device.Get());

        // ImGui フレーム開始
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        // カメラ操作（マウス: 左ドラッグ回転 / 右・中ドラッグパン / ホイールズーム, キー: WASD + QE 移動）
        const float cosPitch = std::cos(cameraPitch);
        const XMVECTOR forwardVec = XMVector3Normalize(XMVectorSet(
            -cosPitch * std::sin(cameraYaw),
            -std::sin(cameraPitch),
            cosPitch * std::cos(cameraYaw),
            0.0f
        ));
        const XMVECTOR worldUp = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        const XMVECTOR rightVec = XMVector3Normalize(XMVector3Cross(worldUp, forwardVec));
        const XMVECTOR camUpVec = XMVector3Cross(forwardVec, rightVec);

        if (!io.WantCaptureMouse) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                cameraYaw   += io.MouseDelta.x * 0.008f;
                cameraPitch  = std::clamp(cameraPitch + io.MouseDelta.y * 0.008f, -1.3f, 1.3f);
            }
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Right) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
                const float panSpeed = cameraDistance * 0.0015f;
                XMVECTOR targetVec = XMLoadFloat3(&cameraTarget);
                targetVec = XMVectorAdd(targetVec, XMVectorScale(rightVec, -io.MouseDelta.x * panSpeed));
                targetVec = XMVectorAdd(targetVec, XMVectorScale(camUpVec, io.MouseDelta.y * panSpeed));
                XMStoreFloat3(&cameraTarget, targetVec);
            }
            if (io.MouseWheel != 0.0f) {
                cameraDistance = std::clamp(cameraDistance - io.MouseWheel * 0.5f, 1.0f, 50.0f);
            }
        }

        if (!io.WantCaptureKeyboard) {
            const float moveSpeed = (io.KeyShift ? 10.0f : 4.0f) * io.DeltaTime;
            XMVECTOR targetVec = XMLoadFloat3(&cameraTarget);
            if (ImGui::IsKeyDown(ImGuiKey_W)) targetVec = XMVectorAdd(targetVec, XMVectorScale(forwardVec, moveSpeed));
            if (ImGui::IsKeyDown(ImGuiKey_S)) targetVec = XMVectorAdd(targetVec, XMVectorScale(forwardVec, -moveSpeed));
            if (ImGui::IsKeyDown(ImGuiKey_D)) targetVec = XMVectorAdd(targetVec, XMVectorScale(rightVec, moveSpeed));
            if (ImGui::IsKeyDown(ImGuiKey_A)) targetVec = XMVectorAdd(targetVec, XMVectorScale(rightVec, -moveSpeed));
            if (ImGui::IsKeyDown(ImGuiKey_E)) targetVec = XMVectorAdd(targetVec, XMVectorScale(worldUp, moveSpeed));
            if (ImGui::IsKeyDown(ImGuiKey_Q)) targetVec = XMVectorAdd(targetVec, XMVectorScale(worldUp, -moveSpeed));
            XMStoreFloat3(&cameraTarget, targetVec);
        }

        UpdateCamera(g_renderCtx, cameraTarget, cameraYaw, cameraPitch, cameraDistance);

        // SunLight の方向を Yaw/Pitch から同期
        g_scene.SetRotationEulerDeg(sunId, {
            XMConvertToDegrees(lightPitch),
            XMConvertToDegrees(lightYaw),
            0.0f
        });

        // コントロールパネル
        auto Tip = [](const char* text) {
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
                ImGui::SetTooltip("%s", text);
            }
        };

        auto syncFromFlags = [&](const PipelineFlags& f) {
            shadowPass.enabled   = f.shadowEnabled;
            ssaoPass.enabled     = f.ssaoEnabled;
            ssrPass.enabled      = f.ssrEnabled;
            edgeRimPass.enabled  = f.edgeRimEnabled;
            bloomPass.enabled    = f.bloomEnabled;
            toneMapPass.exposure = f.exposure;

            if (auto* mr = g_scene.GetMeshRenderer(mainObjId)) {
                mr->albedo    = g_renderCtx.sphereAlbedo;
                mr->metallic  = g_renderCtx.sphereMetallic;
                mr->roughness = g_renderCtx.sphereRoughness;
            }
            if (auto* fl = g_scene.GetMeshRenderer(floorId)) {
                fl->roughness = g_renderCtx.planeRoughness;
            }
        };
        auto captureFlags = [&]() -> PipelineFlags {
            return {
                shadowPass.enabled,
                ssaoPass.enabled,
                ssrPass.enabled,
                edgeRimPass.enabled,
                bloomPass.enabled,
                toneMapPass.exposure
            };
        };

        ImGui::Begin("Lighting Simulation");
        ImGui::Text("FPS: %.1f (%.3f ms)", io.Framerate, 1000.0f / (io.Framerate > 0.0f ? io.Framerate : 1.0f));
        ImGui::Checkbox("Buffer Preview", &showBufferPreview);
        Tip("中間テクスチャ（G-Buffer / Shadow / SSAO / HDR / Bloom）のサムネイル表示を切り替えます");
        ImGui::SameLine();
        ImGui::Checkbox("Hierarchy / Inspector", &showHierarchy);
        Tip("Entity一覧(Hierarchy)とTransform/コンポーネント編集ウィンドウを切り替えます");
        ImGui::Separator();

        if (ImGui::CollapsingHeader("Presets", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (ImGui::Button("Bio7 PBR")) {
                PipelineFlags f = captureFlags();
                PresetManager::ApplyRealisticPBR(g_renderCtx, f);
                syncFromFlags(f);
                presetStatus = "Applied: Bio7 PBR";
            }
            Tip("低露出・深い影・濃いSSAO・強めのビネットによるリアル系PBR");
            ImGui::SameLine();
            if (ImGui::Button("2.5D Anime")) {
                PipelineFlags f = captureFlags();
                PresetManager::ApplyAnime25D(g_renderCtx, f);
                syncFromFlags(f);
                presetStatus = "Applied: 2.5D Anime";
            }
            Tip("Diffuse階調化・アウトライン・リムライト・影色ティントの2.5Dセルルック");
            ImGui::SameLine();
            if (ImGui::Button("Cyber Mirror")) {
                PipelineFlags f = captureFlags();
                PresetManager::ApplyCyberMirror(g_renderCtx, f);
                syncFromFlags(f);
                presetStatus = "Applied: Cyber Mirror";
            }
            Tip("高金属・SSR鏡面床・強Bloom・色収差のスタジオ表現");

            ImGui::InputText("Name", presetName, sizeof(presetName));
            if (ImGui::Button("Save Preset")) {
                const std::filesystem::path p = std::filesystem::path("presets") / (std::string(presetName) + ".cfg");
                if (PresetManager::SavePreset(p, g_renderCtx, captureFlags())) {
                    presetFiles  = PresetManager::ListPresetFiles();
                    presetStatus = "Saved: " + p.filename().string();
                } else {
                    presetStatus = "Save failed";
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Refresh")) {
                presetFiles = PresetManager::ListPresetFiles();
            }

            if (!presetFiles.empty()) {
                selectedPreset = std::clamp(selectedPreset, 0, static_cast<int>(presetFiles.size()) - 1);
                if (ImGui::BeginCombo("Saved", presetFiles[selectedPreset].c_str())) {
                    for (int i = 0; i < static_cast<int>(presetFiles.size()); ++i) {
                        const bool isSel = (selectedPreset == i);
                        if (ImGui::Selectable(presetFiles[i].c_str(), isSel)) {
                            selectedPreset = i;
                        }
                    }
                    ImGui::EndCombo();
                }
                if (ImGui::Button("Load Preset")) {
                    const std::filesystem::path p = std::filesystem::path("presets") / presetFiles[selectedPreset];
                    PipelineFlags f = captureFlags();
                    if (PresetManager::LoadPreset(p, g_renderCtx, f)) {
                        syncFromFlags(f);
                        presetStatus = "Loaded: " + presetFiles[selectedPreset];
                    }
                }
            }
            if (!presetStatus.empty()) {
                ImGui::TextDisabled("%s", presetStatus.c_str());
            }
        }

        const char* viewItems[] = { "Final (ToneMapped)", "Albedo", "Normal", "Roughness", "Metallic", "Depth", "Shadow Map", "SSAO" };
        int viewIndex = static_cast<int>(g_renderCtx.debugView);
        if (ImGui::Combo("View Mode", &viewIndex, viewItems, IM_ARRAYSIZE(viewItems))) {
            g_renderCtx.debugView = static_cast<DebugViewMode>(viewIndex);
        }
        Tip("メイン画面に表示するバッファ（最終結果または各G-Buffer/中間パス）を切り替えます");

        if (ImGui::CollapsingHeader("Camera")) {
            ImGui::Text("L-Drag: Orbit | R/M-Drag: Pan | Wheel: Zoom");
            ImGui::Text("WASD / Q,E: Move (+Shift: Fast)");
            ImGui::Text("Pos: (%.2f, %.2f, %.2f)", g_renderCtx.cameraPos.x, g_renderCtx.cameraPos.y, g_renderCtx.cameraPos.z);
            ImGui::SliderFloat("Distance", &cameraDistance, 1.0f, 50.0f);
            if (ImGui::Button("Reset Camera")) {
                cameraTarget   = { 0.0f, 0.6f, 0.0f };
                cameraYaw      = 0.45f;
                cameraPitch    = 0.30f;
                cameraDistance = 6.0f;
            }
        }

        if (ImGui::CollapsingHeader("Model (Assimp: OBJ/FBX/glTF)", ImGuiTreeNodeFlags_DefaultOpen)) {
            auto applyModelTarget = [&]() {
                if (auto* mr = g_scene.GetMeshRenderer(mainObjId)) {
                    const bool useCustom = g_renderCtx.useCustomModel && customMesh.IsValid();
                    mr->mesh = useCustom ? &customMesh : &sphereMesh;
                    g_scene.SetPosition(mainObjId, useCustom ? XMFLOAT3(0.0f, 0.0f, 0.0f) : XMFLOAT3(0.0f, 0.6f, 0.0f));
                    const float s = useCustom ? g_renderCtx.modelScale : 1.0f;
                    g_scene.SetScale(mainObjId, { s, s, s });
                }
            };

            if (ImGui::Button("Load Model...")) {
                wchar_t fileBuf[MAX_PATH] = {};
                OPENFILENAMEW ofn{};
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner   = hwnd;
                ofn.lpstrFilter = L"3D Models (*.obj;*.fbx;*.gltf;*.glb;*.dae)\0*.obj;*.fbx;*.gltf;*.glb;*.dae\0All Files (*.*)\0*.*\0";
                ofn.lpstrFile   = fileBuf;
                ofn.nMaxFile    = MAX_PATH;
                ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                if (GetOpenFileNameW(&ofn)) {
                    const std::filesystem::path modelPath(fileBuf);
                    if (ModelLoader::Load(g_dx11.device.Get(), g_dx11.context.Get(), modelPath, customMesh, modelError)) {
                        g_renderCtx.useCustomModel = true;
                        const std::u8string u8Name = modelPath.filename().u8string();
                        loadedModelName.assign(reinterpret_cast<const char*>(u8Name.c_str()));
                        applyModelTarget();
                    }
                }
            }
            Tip("AssimpでFBX / glTF / OBJ / COLLADAを読み込み、AABB正規化して床へ接地させます");
            ImGui::SameLine();
            if (customMesh.IsValid()) {
                if (ImGui::Checkbox("Use Model", &g_renderCtx.useCustomModel)) {
                    applyModelTarget();
                }
                Tip("読み込んだモデルとデフォルト球体を切り替えます");
            }
            ImGui::Text("Current: %s (SubMeshes: %zu, Materials: %zu)",
                g_renderCtx.useCustomModel ? loadedModelName.c_str() : "(Sphere)",
                customMesh.GetSubMeshes().size(),
                customMesh.GetMaterials().size());
            if (g_renderCtx.useCustomModel) {
                if (ImGui::SliderFloat("Model Scale", &g_renderCtx.modelScale, 0.1f, 5.0f)) {
                    g_scene.SetScale(mainObjId, { g_renderCtx.modelScale, g_renderCtx.modelScale, g_renderCtx.modelScale });
                }
                Tip("読み込んだモデルの表示倍率を調整します");
                if (auto* mr = g_scene.GetMeshRenderer(mainObjId)) {
                    if (ImGui::Checkbox("Use Model Textures", &g_renderCtx.useModelTextures)) {
                        mr->useTextures = g_renderCtx.useModelTextures;
                    }
                    Tip("モデル付属のAlbedo/Normal/MetallicRoughnessテクスチャを使用します");
                    ImGui::SameLine();
                    if (ImGui::Checkbox("Override PBR", &g_renderCtx.overrideModelPbr)) {
                        mr->overrideMaterial = g_renderCtx.overrideModelPbr;
                    }
                    Tip("ONにすると下のSphere Materialスライダーでテクスチャを上書きできます");
                }
            }
            if (!modelError.empty()) {
                ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", modelError.c_str());
            }
        }

        if (ImGui::CollapsingHeader("Sphere Material (PBR)", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (auto* mr = g_scene.GetMeshRenderer(mainObjId)) {
                if (ImGui::ColorEdit3("Albedo", &g_renderCtx.sphereAlbedo.x)) {
                    mr->albedo = g_renderCtx.sphereAlbedo;
                }
                Tip("物体の基本色（Metallic=1.0のときは鏡面反射の色になります）");
                if (ImGui::SliderFloat("Metallic", &g_renderCtx.sphereMetallic, 0.0f, 1.0f)) {
                    mr->metallic = g_renderCtx.sphereMetallic;
                }
                Tip("金属度（0: プラスチック等の非金属 / 1: 金属。上げると周囲を反射します）");
                if (ImGui::SliderFloat("Roughness", &g_renderCtx.sphereRoughness, 0.04f, 1.0f)) {
                    mr->roughness = g_renderCtx.sphereRoughness;
                }
                Tip("表面の粗さ（小さいほど鏡面ツルツル、大きいほどマットな拡散面）");
            }
            if (auto* fl = g_scene.GetMeshRenderer(floorId)) {
                if (ImGui::SliderFloat("Floor Roughness", &g_renderCtx.planeRoughness, 0.04f, 1.0f)) {
                    fl->roughness = g_renderCtx.planeRoughness;
                }
                Tip("床の粗さ（下げるほどSSRによる球体の映り込みがクッキリします）");
            }
        }

        if (ImGui::CollapsingHeader("2.5D Cel-Look Fusion", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (ImGui::Button("Pure PBR")) { g_renderCtx.toonBlend = 0.0f; }
            ImGui::SameLine();
            if (ImGui::Button("Half 2.5D")) { g_renderCtx.toonBlend = 0.5f; }
            ImGui::SameLine();
            if (ImGui::Button("Full 2.5D")) { g_renderCtx.toonBlend = 1.0f; }

            ImGui::SliderFloat("Toon Blend", &g_renderCtx.toonBlend, 0.0f, 1.0f);
            Tip("0.0: ガチPBR 〜 1.0: 2.5Dセルルックのブレンド率");
            ImGui::SliderFloat("Threshold", &g_renderCtx.toonThreshold, 0.0f, 0.9f);
            Tip("明暗が分かれる境界のしきい値（下げると明るい面積が増えます）");
            ImGui::SliderFloat("Softness", &g_renderCtx.toonSoftness, 0.005f, 0.3f);
            Tip("明暗境界のボケ幅（小さいほどアニメ調のパキッとした境界になります）");
            ImGui::SliderFloat("Shadow Floor", &g_renderCtx.toonShadowFloor, 0.0f, 0.8f);
            Tip("2.5D時の影側の最低明るさ（上げると影が重くなりすぎません）");
            ImGui::SliderFloat("Indirect Sat", &g_renderCtx.toonIndirectSat, 0.5f, 2.5f);
            Tip("2.5D時の間接光（環境光）の彩度ブースト倍率");
            ImGui::SliderFloat("Chara Pitch Scale", &g_renderCtx.charaLightPitchScale, 0.0f, 1.0f);
            Tip("球体(LightingID=1)のみライトの上下角度を寝かせる係数（顔影の軽減）");
            ImGui::ColorEdit3("Shadow Tint", &g_renderCtx.toonShadowTint.x);
            Tip("2.5D時の影側に乗せる色味（青・紫系にするとアニメ調の影になります）");
        }

        if (ImGui::CollapsingHeader("IBL & Environment", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::SliderFloat("IBL Intensity", &g_renderCtx.iblIntensity, 0.0f, 3.0f);
            Tip("環境マップによる間接光と金属映り込みの強さ");
            ImGui::Checkbox("Show Skybox", &g_renderCtx.drawSkybox);
            Tip("背景にプロシージャルな空グラデーションを表示するか切り替えます");
            ImGui::SliderFloat("Exposure", &toneMapPass.exposure, 0.1f, 4.0f);
            Tip("トーンマップ前の全体露出（カメラの明るさ倍率）");
        }

        if (ImGui::CollapsingHeader("Lights (StructuredBuffer)", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (ImGui::Button("+ Point Light")) {
                const EntityId ptId = g_scene.CreateEntity("PointLight");
                g_scene.SetPosition(ptId, { 1.5f, 1.5f, -1.5f });
                LightComponent lc{};
                lc.type      = LightType::Point;
                lc.color     = { 1.0f, 0.9f, 0.7f };
                lc.intensity = 5.0f;
                lc.range     = 8.0f;
                g_scene.AddLight(ptId, lc);
                selectedEntity = ptId;
            }
            ImGui::SameLine();
            if (ImGui::Button("+ Spot Light")) {
                const EntityId spId = g_scene.CreateEntity("SpotLight");
                g_scene.SetPosition(spId, { -2.0f, 2.5f, 1.5f });
                g_scene.SetRotationEulerDeg(spId, { 35.0f, 135.0f, 0.0f });
                LightComponent lc{};
                lc.type      = LightType::Spot;
                lc.color     = { 0.8f, 0.9f, 1.0f };
                lc.intensity = 8.0f;
                lc.range     = 12.0f;
                g_scene.AddLight(spId, lc);
                selectedEntity = spId;
            }

            if (auto* sunLc = g_scene.GetLight(sunId)) {
                ImGui::SliderFloat("Sun Yaw", &lightYaw, -XM_PI, XM_PI);
                ImGui::SliderFloat("Sun Pitch", &lightPitch, 0.05f, XM_PIDIV2 - 0.05f);
                ImGui::ColorEdit3("Sun Color", &sunLc->color.x);
                ImGui::SliderFloat("Sun Intensity", &sunLc->intensity, 0.0f, 20.0f);
            }
            ImGui::TextDisabled("各ライトの詳細は Hierarchy / Inspector で編集できます");
        }

        if (ImGui::CollapsingHeader("Shadow", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Checkbox("Enable Shadow", &shadowPass.enabled);
            Tip("シャドウマップによる影の描画を切り替えます");
            ImGui::Checkbox("PCF Soft Shadow (3x3)", &g_renderCtx.shadowPcf);
            Tip("3x3ハードウェアPCFで影のフチを滑らかにします");
            ImGui::SliderFloat("Depth Bias", &g_renderCtx.shadowBias, 0.0f, 0.01f, "%.5f");
            Tip("表面の縞ノイズ(シャドウアクネ)を抑える深度オフセット（上げすぎると影が浮きます）");
            ImGui::SliderFloat("Normal Bias", &g_renderCtx.shadowNormalBias, 0.0f, 0.1f, "%.4f");
            Tip("法線方向へのオフセットで斜め面のシャドウアクネを抑えます");
        }

        if (ImGui::CollapsingHeader("SSAO", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Checkbox("Enable SSAO", &ssaoPass.enabled);
            Tip("周囲の遮蔽による柔らかな接地影・凹み影のON/OFF");
            ImGui::SliderFloat("Radius", &g_renderCtx.ssaoRadius, 0.05f, 2.0f);
            Tip("遮蔽を探索する半径（大きいほど広い範囲に影が広がります）");
            ImGui::SliderFloat("Bias", &g_renderCtx.ssaoBias, 0.001f, 0.1f, "%.4f");
            Tip("平面に誤って影が出るのを防ぐ深度バイアス");
            ImGui::SliderFloat("Power", &g_renderCtx.ssaoPower, 0.5f, 4.0f);
            Tip("AO影の濃さ（大きいほど接地部がくっきり暗くなります）");
        }

        if (ImGui::CollapsingHeader("SSR (Screen-Space Reflections)", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Checkbox("Enable SSR", &ssrPass.enabled);
            Tip("画面内オブジェクトの鏡面映り込み（SSR）のON/OFF");
            ImGui::SliderFloat("SSR Intensity", &g_renderCtx.ssrIntensity, 0.0f, 2.0f);
            Tip("SSRによる映り込みの強さ");
            ImGui::SliderFloat("Max Roughness", &g_renderCtx.ssrMaxRoughness, 0.05f, 1.0f);
            Tip("この粗さ以下の面だけSSRを計算します（粗い面はIBLに任せて高速化）");
            ImGui::SliderFloat("Max Distance", &g_renderCtx.ssrMaxDistance, 1.0f, 20.0f);
            Tip("反射レイを伸ばす最大距離");
            ImGui::SliderFloat("Step Size", &g_renderCtx.ssrStepSize, 0.03f, 0.5f);
            Tip("レイ1歩の進行幅（小さいほど高精度、大きいほど遠くまで届きます）");
            ImGui::SliderFloat("Thickness", &g_renderCtx.ssrThickness, 0.05f, 1.0f);
            Tip("交差判定で物体の厚みとみなす許容範囲");
        }

        if (ImGui::CollapsingHeader("World Style (Outline & Rim)", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Checkbox("Enable Outline", &g_renderCtx.outlineEnabled);
            Tip("リニア深度＋法線エッジ検出による輪郭線（OutlineMask対象のみ）");
            ImGui::SliderFloat("Outline Width (px)", &g_renderCtx.outlineThickness, 0.5f, 5.0f);
            Tip("輪郭線の太さ（ピクセル単位）");
            ImGui::SliderFloat("Depth Threshold", &g_renderCtx.outlineDepthThreshold, 0.01f, 1.0f);
            Tip("深度差エッジを検出するしきい値");
            ImGui::SliderFloat("Normal Threshold", &g_renderCtx.outlineNormalThreshold, 0.05f, 1.0f);
            Tip("法線の角度変化エッジを検出するしきい値");
            ImGui::ColorEdit3("Outline Color", &g_renderCtx.outlineColor.x);
            ImGui::Separator();
            ImGui::Checkbox("Enable Screen Rim", &g_renderCtx.rimEnabled);
            Tip("深度差による輪郭内側のアニメ調リムライト（HDR加算）");
            ImGui::SliderFloat("Rim Offset (px)", &g_renderCtx.rimOffsetPx, 1.0f, 10.0f);
            Tip("リムライトのフチ幅（ピクセル単位）");
            ImGui::SliderFloat("Rim Depth Thresh", &g_renderCtx.rimDepthThreshold, 0.01f, 1.0f);
            Tip("輪郭の内側と判定する深度差のしきい値");
            ImGui::SliderFloat("Rim Intensity", &g_renderCtx.rimIntensity, 0.0f, 10.0f);
            Tip("リムライトのHDR発光強さ（1.0以上でBloomにも乗ります）");
            ImGui::ColorEdit3("Rim Color", &g_renderCtx.rimColor.x);
        }

        if (ImGui::CollapsingHeader("Bloom & Diffusion", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Checkbox("Enable Bloom/Diff", &bloomPass.enabled);
            Tip("高輝度加算(Bloom)と全体ソフト滲み(Diffusion)のON/OFF");
            ImGui::SliderFloat("Bloom Threshold", &g_renderCtx.bloomThreshold, 0.0f, 5.0f);
            Tip("Bloomで光り始める明るさのしきい値");
            ImGui::SliderFloat("Bloom Intensity", &g_renderCtx.bloomIntensity, 0.0f, 3.0f);
            Tip("抽出した高輝度光の加算強さ");
            ImGui::SliderFloat("Diffusion", &g_renderCtx.diffusionIntensity, 0.0f, 1.0f);
            Tip("画面全体をふわっと持ち上げるディフュージョンフィルター（Screen合成）");
        }

        if (ImGui::CollapsingHeader("Color Grading & Lens", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::SliderFloat("Contrast", &g_renderCtx.gradeContrast, 0.5f, 1.8f);
            Tip("最終出力の明暗差（1.0が標準）");
            ImGui::SliderFloat("Saturation", &g_renderCtx.gradeSaturation, 0.0f, 2.0f);
            Tip("最終出力の彩度（0.0でモノクロ、1.0が標準）");
            ImGui::ColorEdit3("Color Tint", &g_renderCtx.gradeTint.x);
            Tip("画面全体の色味フィルター");
            ImGui::SliderFloat("Vignette", &g_renderCtx.vignetteIntensity, 0.0f, 1.0f);
            Tip("画面四隅を暗くする周辺減光（ビネット）の強さ");
            ImGui::SliderFloat("Chromatic Aberr", &g_renderCtx.chromaticAberration, 0.0f, 0.02f, "%.4f");
            Tip("画面周辺部のRGB色ズレ（色収差）の強さ");
        }

        if (ImGui::CollapsingHeader("Shader Hot-Reload", ImGuiTreeNodeFlags_DefaultOpen)) {
            std::vector<const ShaderHotReload*> shaders;
            for (const auto* s : shadowPass.GetShaders())   shaders.push_back(s);
            for (const auto* s : gbufferPass.GetShaders())  shaders.push_back(s);
            for (const auto* s : ssaoPass.GetShaders())     shaders.push_back(s);
            for (const auto* s : lightingPass.GetShaders()) shaders.push_back(s);
            for (const auto* s : ssrPass.GetShaders())      shaders.push_back(s);
            for (const auto* s : edgeRimPass.GetShaders())  shaders.push_back(s);
            for (const auto* s : bloomPass.GetShaders())    shaders.push_back(s);
            for (const auto* s : toneMapPass.GetShaders())  shaders.push_back(s);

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
        if (showBufferPreview) {
            ImGui::Begin("Buffer Preview", &showBufferPreview);
            ImGui::TextDisabled("クリックで View Mode を切替");
            struct PreviewItem {
                const char*               label;
                ID3D11ShaderResourceView* srv;
                DebugViewMode             mode;
                ImVec2                    size;
            };
            const PreviewItem items[] = {
                { "Albedo (RT0)",   g_renderCtx.rt0AlbedoMetallic.GetSrv(),  DebugViewMode::Albedo,    { 176.0f, 99.0f } },
                { "Normal (RT1)",   g_renderCtx.rt1NormalRoughness.GetSrv(), DebugViewMode::Normal,    { 176.0f, 99.0f } },
                { "Depth",          g_renderCtx.depth.GetSrv(),              DebugViewMode::Depth,     { 176.0f, 99.0f } },
                { "Shadow Map",     g_renderCtx.shadowMap.GetSrv(),          DebugViewMode::ShadowMap, { 128.0f, 128.0f } },
                { "SSAO",           g_renderCtx.ssaoBlurred.GetSrv(),        DebugViewMode::SSAO,      { 176.0f, 99.0f } },
                { "HDR Buffer",     g_renderCtx.GetCurrentHDR().GetSrv(),    DebugViewMode::Final,     { 176.0f, 99.0f } },
                { "Bloom (1/4)",    g_renderCtx.bloomQuarterA.GetSrv(),      DebugViewMode::Final,     { 176.0f, 99.0f } },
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
                    g_renderCtx.debugView = items[i].mode;
                }
                ImGui::PopID();
                ImGui::EndGroup();
            }
            ImGui::End();
        }

        // Scene Hierarchy & Inspector ウィンドウ
        if (showHierarchy) {
            ImGui::Begin("Scene Hierarchy & Inspector", &showHierarchy);
            ImGui::Text("Entities");
            ImGui::BeginChild("EntityList", ImVec2(0, 140), true);
            for (EntityId id : g_scene.GetEntities()) {
                auto* h = g_scene.GetHierarchy(id);
                if (!h) {
                    continue;
                }
                ImGui::PushID(static_cast<int>(id));
                ImGui::Checkbox("##active", &h->active);
                ImGui::SameLine();
                const bool isSelected = (selectedEntity == id);
                if (ImGui::Selectable(h->name.c_str(), isSelected)) {
                    selectedEntity = id;
                }
                ImGui::PopID();
            }
            ImGui::EndChild();

            if (g_scene.IsValid(selectedEntity)) {
                auto* h  = g_scene.GetHierarchy(selectedEntity);
                auto* tr = g_scene.GetTransform(selectedEntity);
                ImGui::Separator();
                ImGui::Text("Inspector: %s (ID: %u)", h ? h->name.c_str() : "?", selectedEntity);

                if (tr && ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
                    XMFLOAT3 pos   = tr->position;
                    XMFLOAT3 euler = tr->rotationEulerDeg;
                    XMFLOAT3 scl   = tr->scale;

                    if (ImGui::DragFloat3("Position", &pos.x, 0.05f)) {
                        g_scene.SetPosition(selectedEntity, pos);
                    }
                    if (ImGui::DragFloat3("Rotation (Deg)", &euler.x, 1.0f)) {
                        g_scene.SetRotationEulerDeg(selectedEntity, euler);
                    }
                    if (ImGui::DragFloat3("Scale", &scl.x, 0.05f, 0.001f, 20.0f)) {
                        g_scene.SetScale(selectedEntity, scl);
                    }
                    Tip("非一様スケール時も WorldInvTranspose により法線が正しく保たれます");
                    if (ImGui::Button("Reset Transform")) {
                        g_scene.SetPosition(selectedEntity, { 0.0f, 0.0f, 0.0f });
                        g_scene.SetRotationEulerDeg(selectedEntity, { 0.0f, 0.0f, 0.0f });
                        g_scene.SetScale(selectedEntity, { 1.0f, 1.0f, 1.0f });
                    }
                }

                if (auto* mr = g_scene.GetMeshRenderer(selectedEntity)) {
                    if (ImGui::CollapsingHeader("MeshRenderer", ImGuiTreeNodeFlags_DefaultOpen)) {
                        ImGui::ColorEdit3("MR Albedo", &mr->albedo.x);
                        ImGui::SliderFloat("MR Metallic", &mr->metallic, 0.0f, 1.0f);
                        ImGui::SliderFloat("MR Roughness", &mr->roughness, 0.04f, 1.0f);
                        ImGui::Checkbox("Cast Shadow", &mr->castShadow);
                        ImGui::Checkbox("Use Textures", &mr->useTextures);
                        ImGui::Checkbox("Override Material", &mr->overrideMaterial);
                    }
                }

                if (auto* lc = g_scene.GetLight(selectedEntity)) {
                    if (ImGui::CollapsingHeader("LightComponent", ImGuiTreeNodeFlags_DefaultOpen)) {
                        const char* typeNames[] = { "Directional", "Point", "Spot" };
                        int typeIdx = static_cast<int>(lc->type);
                        if (ImGui::Combo("Light Type", &typeIdx, typeNames, 3)) {
                            lc->type = static_cast<LightType>(typeIdx);
                        }
                        ImGui::ColorEdit3("Light Color", &lc->color.x);
                        ImGui::SliderFloat("Light Intensity", &lc->intensity, 0.0f, 20.0f);
                        if (lc->type != LightType::Directional) {
                            ImGui::SliderFloat("Light Range", &lc->range, 0.5f, 30.0f);
                        }
                        if (lc->type == LightType::Spot) {
                            ImGui::SliderFloat("Inner Deg", &lc->innerDeg, 1.0f, 80.0f);
                            ImGui::SliderFloat("Outer Deg", &lc->outerDeg, 2.0f, 89.0f);
                        }
                        if (selectedEntity != sunId && ImGui::Button("Delete Entity")) {
                            g_scene.DestroyEntity(selectedEntity);
                            selectedEntity = mainObjId;
                        }
                    }
                }
            }
            ImGui::End();
        }

        ImGui::Render();

        // シーン Transform 更新 & ライト同期
        g_scene.UpdateTransforms();
        g_scene.SyncLightsToContext(g_renderCtx);

        // パイプライン実行
        shadowPass.Execute(g_renderCtx);
        gbufferPass.Execute(g_renderCtx);
        ssaoPass.Execute(g_renderCtx);
        lightingPass.Execute(g_renderCtx);
        ssrPass.Execute(g_renderCtx);
        edgeRimPass.Execute(g_renderCtx);
        bloomPass.Execute(g_renderCtx);
        toneMapPass.Execute(g_renderCtx);

        // バックバッファへ ImGui を重ねて描画
        ID3D11RenderTargetView* rtv = g_dx11.backBufferRtv.Get();
        g_dx11.context->OMSetRenderTargets(1, &rtv, nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        g_dx11.swapChain->Present(1, 0);
    }

    // ImGui 終了処理
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    return static_cast<int>(msg.wParam);
}
