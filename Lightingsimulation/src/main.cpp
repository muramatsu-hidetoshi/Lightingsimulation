#include <windows.h>
#include <d3d11.h>
#include <dxgi1_6.h>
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
#include "ImGuizmo.h"

#include "Core/AssetDatabase.h"
#include "Core/PresetManager.h"
#include "Core/SceneSerializer.h"
#include "Graphics/RenderContext.h"
#include "Graphics/Mesh.h"
#include "Scene/Scene.h"
#include "UI/EditorState.h"
#include "UI/ControlPanel.h"
#include "UI/HierarchyPanel.h"
#include "UI/InspectorPanel.h"
#include "UI/ProjectPanel.h"
#include "UI/LightGizmoOverlay.h"
#include "Passes/ShadowPass.h"
#include "Passes/GBufferPass.h"
#include "Passes/SSAOPass.h"
#include "Passes/LightingPass.h"
#include "Passes/SSRPass.h"
#include "Passes/VolumetricFogPass.h"
#include "Passes/EdgeRimPass.h"
#include "Passes/BloomPass.h"
#include "Passes/ToneMapPass.h"
#include "Passes/SMAAPass.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "comdlg32.lib")

// ハイブリッドGPU環境で外部GPU（dGPU）を優先選択させるためのドライバヒント
extern "C" {
    __declspec(dllexport) DWORD NvOptimusEnablement = 0x00000001;
    __declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}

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
    std::string                    adapterName = "Unknown";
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

/// ワイド文字列を UTF-8 文字列へ変換する。
std::string WideToUtf8(const wchar_t* wide) {
    if (!wide || !*wide) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) {
        return {};
    }
    std::string result(static_cast<size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, result.data(), size, nullptr, nullptr);
    return result;
}

/// 最も性能の高いハードウェア GPU アダプタを選択する。
ComPtr<IDXGIAdapter1> SelectBestAdapter(
    IDXGIFactory1* factory,
    const D3D_FEATURE_LEVEL* featureLevels,
    UINT featureLevelCount,
    std::string& outName
) {
    auto isUsableHardwareAdapter = [&](IDXGIAdapter1* adapter, DXGI_ADAPTER_DESC1& outDesc) -> bool {
        if (!adapter || FAILED(adapter->GetDesc1(&outDesc))) {
            return false;
        }
        if (outDesc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
            return false;
        }
        return SUCCEEDED(D3D11CreateDevice(
            adapter,
            D3D_DRIVER_TYPE_UNKNOWN,
            nullptr,
            0,
            featureLevels,
            featureLevelCount,
            D3D11_SDK_VERSION,
            nullptr,
            nullptr,
            nullptr
        ));
    };

    // DXGI 1.6 の GPU プリファレンス列挙（高パフォーマンス優先）を優先使用
    ComPtr<IDXGIFactory6> factory6;
    if (SUCCEEDED(factory->QueryInterface(IID_PPV_ARGS(&factory6)))) {
        ComPtr<IDXGIAdapter1> adapter;
        for (UINT i = 0;
             factory6->EnumAdapterByGpuPreference(
                 i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)) != DXGI_ERROR_NOT_FOUND;
             ++i) {
            DXGI_ADAPTER_DESC1 desc{};
            if (isUsableHardwareAdapter(adapter.Get(), desc)) {
                outName = WideToUtf8(desc.Description);
                return adapter;
            }
            adapter.Reset();
        }
    }

    // フォールバック: 専用 VRAM 容量が最大のハードウェアアダプタを選択
    ComPtr<IDXGIAdapter1> bestAdapter;
    SIZE_T bestVram = 0;
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 desc{};
        if (isUsableHardwareAdapter(adapter.Get(), desc)) {
            if (!bestAdapter || desc.DedicatedVideoMemory > bestVram) {
                bestVram = desc.DedicatedVideoMemory;
                bestAdapter = adapter;
                outName = WideToUtf8(desc.Description);
            }
        }
        adapter.Reset();
    }
    return bestAdapter;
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

    ComPtr<IDXGIFactory1> dxgiFactory;
    ComPtr<IDXGIAdapter1> adapter;
    if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&dxgiFactory)))) {
        adapter = SelectBestAdapter(dxgiFactory.Get(), featureLevels, _countof(featureLevels), state.adapterName);
    }

    // アダプタを明示指定する場合は D3D_DRIVER_TYPE_UNKNOWN が必須
    const D3D_DRIVER_TYPE driverType = adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE;

    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        adapter.Get(),
        driverType,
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

    Mesh sphereMesh   = Mesh::CreateSphere(g_dx11.device.Get(), 0.6f, 48, 24);
    Mesh planeMesh    = Mesh::CreatePlane(g_dx11.device.Get(), 16.0f, 16.0f);
    Mesh cubeMesh     = Mesh::CreateCube(g_dx11.device.Get(), 1.0f);
    Mesh tetraMesh    = Mesh::CreateTetrahedron(g_dx11.device.Get(), 0.75f);
    Mesh capsuleMesh  = Mesh::CreateCapsule(g_dx11.device.Get(), 0.45f, 0.8f, 32, 12);
    Mesh cylinderMesh = Mesh::CreateCylinder(g_dx11.device.Get(), 0.5f, 1.4f, 32);
    Mesh coneMesh     = Mesh::CreateCone(g_dx11.device.Get(), 0.6f, 1.4f, 32);
    Mesh torusMesh    = Mesh::CreateTorus(g_dx11.device.Get(), 0.65f, 0.25f, 40, 24);
    if (!sphereMesh.IsValid() || !planeMesh.IsValid() || !cubeMesh.IsValid() ||
        !tetraMesh.IsValid() || !capsuleMesh.IsValid() || !cylinderMesh.IsValid() ||
        !coneMesh.IsValid() || !torusMesh.IsValid()) {
        MessageBoxW(hwnd, L"メッシュの初期化に失敗しました。", L"Error", MB_OK | MB_ICONERROR);
        return -1;
    }
    g_renderCtx.sphereMesh = &sphereMesh;
    g_renderCtx.planeMesh  = &planeMesh;

    ShadowPass   shadowPass;
    GBufferPass  gbufferPass;
    SSAOPass     ssaoPass;
    LightingPass lightingPass;
    SSRPass           ssrPass;
    VolumetricFogPass volumetricFogPass;
    EdgeRimPass       edgeRimPass;
    BloomPass         bloomPass;
    ToneMapPass       toneMapPass;
    SMAAPass          smaaPass;
    if (!shadowPass.Initialize(g_dx11.device.Get()) ||
        !gbufferPass.Initialize(g_dx11.device.Get()) ||
        !ssaoPass.Initialize(g_dx11.device.Get()) ||
        !lightingPass.Initialize(g_dx11.device.Get(), g_dx11.context.Get()) ||
        !ssrPass.Initialize(g_dx11.device.Get()) ||
        !volumetricFogPass.Initialize(g_dx11.device.Get()) ||
        !edgeRimPass.Initialize(g_dx11.device.Get()) ||
        !bloomPass.Initialize(g_dx11.device.Get()) ||
        !toneMapPass.Initialize(g_dx11.device.Get()) ||
        !smaaPass.Initialize(g_dx11.device.Get())) {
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

    AssetDatabase assetDb;
    assetDb.Initialize(g_dx11.device.Get(), g_dx11.context.Get(), "assets");

    EditorState editorState{};
    editorState.hwnd        = hwnd;
    editorState.device      = g_dx11.device.Get();
    editorState.context     = g_dx11.context.Get();
    editorState.assetDb     = &assetDb;
    editorState.sphereMesh   = &sphereMesh;
    editorState.planeMesh    = &planeMesh;
    editorState.cubeMesh     = &cubeMesh;
    editorState.tetraMesh    = &tetraMesh;
    editorState.capsuleMesh  = &capsuleMesh;
    editorState.cylinderMesh = &cylinderMesh;
    editorState.coneMesh     = &coneMesh;
    editorState.torusMesh    = &torusMesh;
    editorState.adapterName = g_dx11.adapterName;
    editorState.presetFiles = PresetManager::ListPresetFiles();

    PipelinePasses passes{
        &shadowPass, &gbufferPass, &ssaoPass, &lightingPass,
        &ssrPass, &volumetricFogPass, &edgeRimPass, &bloomPass, &toneMapPass, &smaaPass
    };

    // ミニ ECS シーンの構築
    Scene g_scene;
    g_renderCtx.scene = &g_scene;

    editorState.floorId = g_scene.CreateEntity("Floor");
    {
        MeshRendererComponent mr{};
        mr.mesh        = &planeMesh;
        mr.meshSource  = MeshSourceType::Plane;
        mr.albedo      = { 0.45f, 0.45f, 0.48f };
        mr.metallic    = 0.0f;
        mr.roughness   = g_renderCtx.planeRoughness;
        mr.materialId  = 1;
        mr.lightingId  = 0;
        mr.outlineMask = 0;
        mr.useChecker  = true;
        mr.useTextures = false;
        g_scene.AddMeshRenderer(editorState.floorId, mr);
    }

    editorState.mainObjId = g_scene.CreateEntity("MainObject");
    {
        g_scene.SetPosition(editorState.mainObjId, { 0.0f, 0.6f, 0.0f });
        MeshRendererComponent mr{};
        mr.mesh        = &sphereMesh;
        mr.meshSource  = MeshSourceType::Sphere;
        mr.albedo      = g_renderCtx.sphereAlbedo;
        mr.metallic    = g_renderCtx.sphereMetallic;
        mr.roughness   = g_renderCtx.sphereRoughness;
        mr.materialId  = 1;
        mr.lightingId  = 1;
        mr.outlineMask = 1;
        mr.useTextures = true;
        g_scene.AddMeshRenderer(editorState.mainObjId, mr);
    }

    editorState.sunId = g_scene.CreateEntity("SunLight");
    {
        LightComponent lc{};
        lc.type        = LightType::Directional;
        lc.color       = { 1.0f, 0.96f, 0.90f };
        lc.intensity   = 2.8f;
        lc.shadowIndex = 0;
        g_scene.AddLight(editorState.sunId, lc);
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

    editorState.selectedEntity = editorState.mainObjId;
    SceneSerializer::LoadLastSceneOnStartup("editor_settings.json", g_scene, g_renderCtx, passes, editorState);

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
        volumetricFogPass.UpdateShaders(g_dx11.device.Get());
        edgeRimPass.UpdateShaders(g_dx11.device.Get());
        bloomPass.UpdateShaders(g_dx11.device.Get());
        toneMapPass.UpdateShaders(g_dx11.device.Get());
        smaaPass.UpdateShaders(g_dx11.device.Get());

        // ImGui フレーム開始
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        ImGuizmo::BeginFrame();

        // カメラ操作（Gizmo 操作中・ホバー中はカメラをロック）
        const float cosPitch = std::cos(editorState.cameraPitch);
        const XMVECTOR forwardVec = XMVector3Normalize(XMVectorSet(
            -cosPitch * std::sin(editorState.cameraYaw),
            -std::sin(editorState.cameraPitch),
            cosPitch * std::cos(editorState.cameraYaw),
            0.0f
        ));
        const XMVECTOR worldUp = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        const XMVECTOR rightVec = XMVector3Normalize(XMVector3Cross(worldUp, forwardVec));
        const XMVECTOR camUpVec = XMVector3Cross(forwardVec, rightVec);

        g_renderCtx.time += io.DeltaTime;

        if (!io.WantCaptureMouse && !ImGuizmo::IsOver() && !ImGuizmo::IsUsing()) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                editorState.cameraYaw   += io.MouseDelta.x * 0.008f;
                editorState.cameraPitch  = std::clamp(editorState.cameraPitch + io.MouseDelta.y * 0.008f, -1.3f, 1.3f);
            }
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Right) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
                const float panSpeed = editorState.cameraDistance * 0.0015f;
                XMVECTOR targetVec = XMLoadFloat3(&editorState.cameraTarget);
                targetVec = XMVectorAdd(targetVec, XMVectorScale(rightVec, -io.MouseDelta.x * panSpeed));
                targetVec = XMVectorAdd(targetVec, XMVectorScale(camUpVec, io.MouseDelta.y * panSpeed));
                XMStoreFloat3(&editorState.cameraTarget, targetVec);
            }
            if (io.MouseWheel != 0.0f) {
                editorState.cameraDistance = std::clamp(editorState.cameraDistance - io.MouseWheel * 0.5f, 1.0f, 50.0f);
            }
        }

        if (!io.WantCaptureKeyboard) {
            const float moveSpeed = (io.KeyShift ? 10.0f : 4.0f) * io.DeltaTime;
            XMVECTOR targetVec = XMLoadFloat3(&editorState.cameraTarget);
            if (ImGui::IsKeyDown(ImGuiKey_W)) targetVec = XMVectorAdd(targetVec, XMVectorScale(forwardVec, moveSpeed));
            if (ImGui::IsKeyDown(ImGuiKey_S)) targetVec = XMVectorAdd(targetVec, XMVectorScale(forwardVec, -moveSpeed));
            if (ImGui::IsKeyDown(ImGuiKey_D)) targetVec = XMVectorAdd(targetVec, XMVectorScale(rightVec, moveSpeed));
            if (ImGui::IsKeyDown(ImGuiKey_A)) targetVec = XMVectorAdd(targetVec, XMVectorScale(rightVec, -moveSpeed));
            if (ImGui::IsKeyDown(ImGuiKey_E)) targetVec = XMVectorAdd(targetVec, XMVectorScale(worldUp, moveSpeed));
            if (ImGui::IsKeyDown(ImGuiKey_Q)) targetVec = XMVectorAdd(targetVec, XMVectorScale(worldUp, -moveSpeed));
            XMStoreFloat3(&editorState.cameraTarget, targetVec);

            if (ImGui::IsKeyPressed(ImGuiKey_1)) editorState.gizmoOp = ImGuizmo::TRANSLATE;
            if (ImGui::IsKeyPressed(ImGuiKey_2)) editorState.gizmoOp = ImGuizmo::ROTATE;
            if (ImGui::IsKeyPressed(ImGuiKey_3)) editorState.gizmoOp = ImGuizmo::SCALE;
        }

        UpdateCamera(g_renderCtx, editorState.cameraTarget, editorState.cameraYaw, editorState.cameraPitch, editorState.cameraDistance);

        // SunLight の方向を Yaw/Pitch から同期
        g_scene.SetRotationEulerDeg(editorState.sunId, {
            XMConvertToDegrees(editorState.lightPitch),
            XMConvertToDegrees(editorState.lightYaw),
            0.0f
        });

        // UI パネル描画
        ControlPanel::Draw(g_scene, g_renderCtx, editorState, passes, io);
        HierarchyPanel::Draw(g_scene, editorState);
        InspectorPanel::Draw(g_scene, g_renderCtx, editorState);
        ProjectPanel::Draw(g_scene, g_renderCtx, editorState, passes);

        // Gizmo 描画・操作 (選択中 Entity の WorldMatrix を操作し、親逆行列で Local へ書き戻す)
        g_scene.UpdateTransforms();
        const bool lightPicked = LightGizmoOverlay::Draw(g_scene, g_renderCtx, editorState, io);

        // 3D ビューポートのマウスピッキング (ライトアイコン優先、ドラッグ < 4px の左クリック解放時)
        static bool   s_pickCandidate = false;
        static ImVec2 s_pickStartPos{};
        if (lightPicked) {
            s_pickCandidate = false;
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (!io.WantCaptureMouse && !ImGuizmo::IsOver() && !ImGuizmo::IsUsing()) {
                s_pickCandidate = true;
                s_pickStartPos  = io.MousePos;
            } else {
                s_pickCandidate = false;
            }
        }
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            if (s_pickCandidate && !io.WantCaptureMouse && !ImGuizmo::IsOver() && !ImGuizmo::IsUsing()) {
                const float dx = io.MousePos.x - s_pickStartPos.x;
                const float dy = io.MousePos.y - s_pickStartPos.y;
                if (dx * dx + dy * dy < 16.0f) {
                    const uint32_t pickedId = g_renderCtx.PickEntityAt(
                        static_cast<int>(io.MousePos.x),
                        static_cast<int>(io.MousePos.y)
                    );
                    const EntityId pickedEntity = static_cast<EntityId>(pickedId);
                    if (pickedEntity != kInvalidEntity && g_scene.IsValid(pickedEntity)) {
                        editorState.selectedEntity = pickedEntity;
                    }
                }
            }
            s_pickCandidate = false;
        }
        if (editorState.enableGizmo && g_scene.IsValid(editorState.selectedEntity) && g_renderCtx.width > 0 && g_renderCtx.height > 0) {
            if (const auto* tr = g_scene.GetTransform(editorState.selectedEntity)) {
                XMFLOAT4X4 worldMat = tr->worldMatrix;

                ImGuizmo::SetOrthographic(false);
                ImGuizmo::SetDrawlist(ImGui::GetBackgroundDrawList());
                ImGuizmo::SetRect(0.0f, 0.0f, static_cast<float>(g_renderCtx.width), static_cast<float>(g_renderCtx.height));

                const ImGuizmo::MODE effectiveMode = (editorState.gizmoOp == ImGuizmo::SCALE) ? ImGuizmo::LOCAL : editorState.gizmoMode;
                if (ImGuizmo::Manipulate(
                    &g_renderCtx.view._11,
                    &g_renderCtx.proj._11,
                    editorState.gizmoOp,
                    effectiveMode,
                    &worldMat._11
                )) {
                    XMMATRIX newWorld = XMLoadFloat4x4(&worldMat);
                    XMMATRIX newLocal = newWorld;
                    if (const auto* h = g_scene.GetHierarchy(editorState.selectedEntity); h && h->parent != kInvalidEntity) {
                        if (const auto* parentTr = g_scene.GetTransform(h->parent)) {
                            const XMMATRIX parentWorld = XMLoadFloat4x4(&parentTr->worldMatrix);
                            newLocal = newWorld * XMMatrixInverse(nullptr, parentWorld);
                        }
                    }

                    XMVECTOR sVec{}, rVec{}, tVec{};
                    if (XMMatrixDecompose(&sVec, &rVec, &tVec, newLocal)) {
                        XMFLOAT3 pos{}, scl{};
                        XMFLOAT4 quat{};
                        XMStoreFloat3(&pos, tVec);
                        XMStoreFloat4(&quat, rVec);
                        XMStoreFloat3(&scl, sVec);
                        g_scene.SetPosition(editorState.selectedEntity, pos);
                        g_scene.SetRotationQuat(editorState.selectedEntity, quat);
                        g_scene.SetScale(editorState.selectedEntity, scl);
                        g_scene.UpdateTransforms();
                    }
                }
            }
        }

        ImGui::Render();

        // アニメーション更新 & ライト同期
        g_scene.UpdateAnimations(io.DeltaTime);
        g_scene.SyncLightsToContext(g_renderCtx);

        // パイプライン実行
        shadowPass.Execute(g_renderCtx);
        gbufferPass.Execute(g_renderCtx);
        ssaoPass.Execute(g_renderCtx);
        lightingPass.Execute(g_renderCtx);
        ssrPass.Execute(g_renderCtx);
        volumetricFogPass.Execute(g_renderCtx);
        edgeRimPass.Execute(g_renderCtx);
        bloomPass.Execute(g_renderCtx);
        toneMapPass.Execute(g_renderCtx);
        smaaPass.Execute(g_renderCtx);

        // バックバッファへ ImGui を重ねて描画
        ID3D11RenderTargetView* rtv = g_dx11.backBufferRtv.Get();
        g_dx11.context->OMSetRenderTargets(1, &rtv, nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        g_dx11.swapChain->Present(1, 0);
    }

    SceneSerializer::SaveEditorSettings("editor_settings.json", editorState);

    // ImGui 終了処理
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    return static_cast<int>(msg.wParam);
}
