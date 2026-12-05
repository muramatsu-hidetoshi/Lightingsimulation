#include <windows.h>
#include <commdlg.h>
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
#include "imgui_internal.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "ImGuizmo.h"

#include "Core/AssetDatabase.h"
#include "Core/JsonUtil.h"
#include "Core/PresetManager.h"
#include "Core/SceneSerializer.h"
#include "Core/UndoHistory.h"
#include "Graphics/RenderContext.h"
#include "Graphics/GpuProfiler.h"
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
#include "Passes/ForwardTransparentPass.h"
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

bool g_closeRequested = false;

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
    case WM_CLOSE:
        g_closeRequested = true;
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
    ForwardTransparentPass forwardTransparentPass;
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
        !forwardTransparentPass.Initialize(g_dx11.device.Get()) ||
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
    io.IniFilename  = "imgui_layout_v2.ini";

    // モダン・ダークエディタテーマ適用
    ImGui::StyleColorsDark();
    {
        ImGuiStyle& style = ImGui::GetStyle();
        style.WindowPadding     = ImVec2(8.0f, 8.0f);
        style.FramePadding      = ImVec2(6.0f, 4.0f);
        style.ItemSpacing       = ImVec2(8.0f, 5.0f);
        style.WindowRounding    = 0.0f;
        style.FrameRounding     = 4.0f;
        style.GrabRounding      = 3.0f;
        style.TabRounding       = 4.0f;
        style.ScrollbarRounding = 4.0f;
        style.WindowBorderSize  = 1.0f;
        style.FrameBorderSize   = 0.0f;

        ImVec4* c = style.Colors;
        c[ImGuiCol_WindowBg]             = ImVec4(0.11f, 0.12f, 0.14f, 0.96f);
        c[ImGuiCol_ChildBg]              = ImVec4(0.10f, 0.11f, 0.13f, 1.00f);
        c[ImGuiCol_PopupBg]              = ImVec4(0.12f, 0.13f, 0.16f, 0.98f);
        c[ImGuiCol_Border]               = ImVec4(0.22f, 0.24f, 0.28f, 0.70f);
        c[ImGuiCol_FrameBg]              = ImVec4(0.17f, 0.19f, 0.23f, 1.00f);
        c[ImGuiCol_FrameBgHovered]       = ImVec4(0.23f, 0.26f, 0.32f, 1.00f);
        c[ImGuiCol_FrameBgActive]        = ImVec4(0.27f, 0.31f, 0.38f, 1.00f);
        c[ImGuiCol_TitleBg]              = ImVec4(0.09f, 0.10f, 0.12f, 1.00f);
        c[ImGuiCol_TitleBgActive]        = ImVec4(0.13f, 0.15f, 0.19f, 1.00f);
        c[ImGuiCol_MenuBarBg]            = ImVec4(0.09f, 0.10f, 0.12f, 1.00f);
        c[ImGuiCol_Header]               = ImVec4(0.20f, 0.34f, 0.54f, 0.55f);
        c[ImGuiCol_HeaderHovered]        = ImVec4(0.25f, 0.45f, 0.72f, 0.80f);
        c[ImGuiCol_HeaderActive]         = ImVec4(0.28f, 0.50f, 0.80f, 1.00f);
        c[ImGuiCol_Button]               = ImVec4(0.20f, 0.23f, 0.28f, 1.00f);
        c[ImGuiCol_ButtonHovered]        = ImVec4(0.27f, 0.44f, 0.68f, 1.00f);
        c[ImGuiCol_ButtonActive]         = ImVec4(0.22f, 0.38f, 0.60f, 1.00f);
        c[ImGuiCol_Tab]                  = ImVec4(0.12f, 0.13f, 0.16f, 1.00f);
        c[ImGuiCol_TabHovered]           = ImVec4(0.25f, 0.44f, 0.70f, 0.85f);
        c[ImGuiCol_TabSelected]          = ImVec4(0.20f, 0.37f, 0.60f, 1.00f);
        c[ImGuiCol_TabDimmed]            = ImVec4(0.10f, 0.11f, 0.13f, 1.00f);
        c[ImGuiCol_TabDimmedSelected]    = ImVec4(0.15f, 0.22f, 0.32f, 1.00f);
        c[ImGuiCol_SliderGrab]           = ImVec4(0.32f, 0.56f, 0.86f, 1.00f);
        c[ImGuiCol_SliderGrabActive]     = ImVec4(0.42f, 0.66f, 0.96f, 1.00f);
        c[ImGuiCol_CheckMark]            = ImVec4(0.42f, 0.68f, 0.98f, 1.00f);
    }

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

    ShowWindow(hwnd, SW_SHOWMAXIMIZED);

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
        &shadowPass, &gbufferPass, &ssaoPass, &lightingPass, &forwardTransparentPass,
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

    UndoHistory undoHistory;
    undoHistory.Reset(SceneSerializer::BuildSceneJson(g_scene, g_renderCtx, passes, editorState, true));
    editorState.resetUndoHistory = false;

    GpuProfiler gpuProfiler;
    gpuProfiler.Initialize(g_dx11.device.Get());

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
        forwardTransparentPass.UpdateShaders(g_dx11.device.Get());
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

        static float s_statusTimer = 0.0f;
        static std::string s_statusBanner;
        if (s_statusTimer > 0.0f) {
            s_statusTimer = (std::max)(0.0f, s_statusTimer - io.DeltaTime);
        }

        auto showBanner = [&](const std::string& msg) {
            s_statusBanner = msg;
            s_statusTimer  = 2.5f;
        };

        auto saveSceneToPath = [&](const std::filesystem::path& path) -> bool {
            std::string err;
            if (SceneSerializer::SaveScene(path, g_scene, g_renderCtx, passes, editorState, err)) {
                const std::string fileName = JsonUtil::PathToUtf8(path.filename());
                editorState.presetStatus = "Scene Saved: " + fileName;
                editorState.modelError.clear();
                showBanner("Saved: " + fileName);
                return true;
            }
            editorState.modelError = err;
            showBanner("Save Failed");
            return false;
        };

        auto saveCurrentScene = [&]() -> bool {
            if (!editorState.currentScenePath.empty()) {
                return saveSceneToPath(JsonUtil::Utf8ToPath(editorState.currentScenePath));
            }
            const std::string safeName = editorState.currentSceneName.empty()
                ? std::string("default")
                : editorState.currentSceneName;
            return saveSceneToPath(assetDb.GetAssetsRoot() / "Scenes" / (safeName + ".scene.json"));
        };

        auto saveSceneAs = [&]() {
            wchar_t fileBuf[MAX_PATH] = {};
            const std::string safeName = editorState.currentSceneName.empty()
                ? std::string("scene")
                : editorState.currentSceneName;
            const std::wstring defaultW = JsonUtil::Utf8ToPath(safeName + ".scene.json").wstring();
            wcsncpy_s(fileBuf, defaultW.c_str(), _TRUNCATE);

            const auto scenesDir = assetDb.GetAssetsRoot() / "Scenes";
            const std::wstring initDir = scenesDir.wstring();
            OPENFILENAMEW ofn{};
            ofn.lStructSize     = sizeof(ofn);
            ofn.hwndOwner       = hwnd;
            ofn.lpstrFilter     = L"Scene JSON (*.scene.json)\0*.scene.json\0All Files (*.*)\0*.*\0";
            ofn.lpstrInitialDir = initDir.c_str();
            ofn.lpstrFile       = fileBuf;
            ofn.nMaxFile        = MAX_PATH;
            ofn.lpstrDefExt     = L"scene.json";
            ofn.Flags           = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
            if (GetSaveFileNameW(&ofn)) {
                saveSceneToPath(std::filesystem::path(fileBuf));
            }
        };

        auto openSceneDialog = [&]() {
            wchar_t fileBuf[MAX_PATH] = {};
            const auto scenesDir = assetDb.GetAssetsRoot() / "Scenes";
            const std::wstring initDir = scenesDir.wstring();
            OPENFILENAMEW ofn{};
            ofn.lStructSize     = sizeof(ofn);
            ofn.hwndOwner       = hwnd;
            ofn.lpstrFilter     = L"Scene JSON (*.scene.json)\0*.scene.json\0All Files (*.*)\0*.*\0";
            ofn.lpstrInitialDir = initDir.c_str();
            ofn.lpstrFile       = fileBuf;
            ofn.nMaxFile        = MAX_PATH;
            ofn.Flags           = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
            if (GetOpenFileNameW(&ofn)) {
                std::string err;
                const std::filesystem::path p(fileBuf);
                if (SceneSerializer::LoadScene(p, g_scene, g_renderCtx, passes, editorState, err)) {
                    editorState.modelError.clear();
                    showBanner("Loaded: " + JsonUtil::PathToUtf8(p.filename()));
                } else {
                    editorState.modelError = err;
                    showBanner("Load Failed");
                }
            }
        };

        auto performUndo = [&]() {
            if (const auto* snap = undoHistory.StepUndo()) {
                if (SceneSerializer::ApplySceneJson(*snap, g_scene, g_renderCtx, passes, editorState, true)) {
                    undoHistory.SyncCurrent(SceneSerializer::BuildSceneJson(g_scene, g_renderCtx, passes, editorState, true));
                    showBanner("Undo");
                }
            }
        };

        auto performRedo = [&]() {
            if (const auto* snap = undoHistory.StepRedo()) {
                if (SceneSerializer::ApplySceneJson(*snap, g_scene, g_renderCtx, passes, editorState, true)) {
                    undoHistory.SyncCurrent(SceneSerializer::BuildSceneJson(g_scene, g_renderCtx, passes, editorState, true));
                    showBanner("Redo");
                }
            }
        };

        auto requestOpenSceneDialog = [&]() {
            if (editorState.isDirty) {
                editorState.pendingDiscardAction = EditorState::PendingDiscardAction::OpenSceneDialog;
            } else {
                openSceneDialog();
            }
        };

        if (g_closeRequested) {
            g_closeRequested = false;
            if (editorState.isDirty) {
                editorState.pendingDiscardAction = EditorState::PendingDiscardAction::ExitApp;
            } else {
                DestroyWindow(hwnd);
            }
        }

        // 上部ツールバー & DockSpace（中央透過 + ウィンドウサイズ可変追従）
        static bool s_resetDockLayout = !std::filesystem::exists("imgui_layout_v2.ini");
        if (ImGui::BeginMainMenuBar()) {
            if (ImGui::BeginMenu("File")) {
                if (ImGui::MenuItem("Save Scene", "Ctrl+S")) {
                    saveCurrentScene();
                }
                if (ImGui::MenuItem("Save Scene As...", "Ctrl+Shift+S")) {
                    saveSceneAs();
                }
                if (ImGui::MenuItem("Open Scene...", "Ctrl+O")) {
                    requestOpenSceneDialog();
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Exit", "Alt+F4")) {
                    PostMessageW(hwnd, WM_CLOSE, 0, 0);
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Edit")) {
                if (ImGui::MenuItem("Undo", "Ctrl+Z", false, undoHistory.CanUndo())) {
                    performUndo();
                }
                if (ImGui::MenuItem("Redo", "Ctrl+Y", false, undoHistory.CanRedo())) {
                    performRedo();
                }
                ImGui::EndMenu();
            }
            ImGui::Separator();

            const char* viewItems[] = { "Final", "Albedo", "Normal", "Roughness", "Metallic", "Depth", "ShadowMap", "SSAO" };
            int viewIdx = static_cast<int>(g_renderCtx.debugView);
            ImGui::TextDisabled("View");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(120.0f);
            if (ImGui::Combo("##TopViewMode", &viewIdx, viewItems, IM_ARRAYSIZE(viewItems))) {
                g_renderCtx.debugView = static_cast<DebugViewMode>(viewIdx);
            }
            ImGui::Separator();

            if (ImGui::BeginMenu("Panels")) {
                ImGui::MenuItem("Scene Hierarchy", nullptr, &editorState.showHierarchy);
                ImGui::MenuItem("Inspector", nullptr, &editorState.showInspector);
                ImGui::MenuItem("Project", nullptr, &editorState.showProject);
                ImGui::MenuItem("Buffer Preview", nullptr, &editorState.showBufferPreview);
                ImGui::MenuItem("Light Gizmos", nullptr, &editorState.showLightGizmos);
                ImGui::EndMenu();
            }
            if (ImGui::SmallButton("Reset Layout")) {
                s_resetDockLayout = true;
            }
            if (s_statusTimer > 0.0f && !s_statusBanner.empty()) {
                ImGui::Separator();
                ImGui::TextColored(ImVec4(0.4f, 0.95f, 0.55f, 1.0f), "%s", s_statusBanner.c_str());
            }

            char perfBuf[160]{};
            snprintf(perfBuf, sizeof(perfBuf), "%.1f FPS (%.2f ms) | %s",
                io.Framerate,
                1000.0f / (io.Framerate > 0.0f ? io.Framerate : 1.0f),
                editorState.adapterName.c_str());
            const float textW = ImGui::CalcTextSize(perfBuf).x;
            const float avail = ImGui::GetContentRegionAvail().x;
            if (avail > textW + 12.0f) {
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + avail - textW - 4.0f);
            }
            ImGui::TextDisabled("%s", perfBuf);
            ImGui::EndMainMenuBar();
        }

        {
            ImGuiViewport* vp = ImGui::GetMainViewport();
            const ImGuiID dockspaceId = ImGui::GetID("MainEditorDockSpace");
            if (s_resetDockLayout) {
                s_resetDockLayout = false;
                ImGui::DockBuilderRemoveNode(dockspaceId);
                ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace | ImGuiDockNodeFlags_PassthruCentralNode);
                ImGui::DockBuilderSetNodeSize(dockspaceId, vp->WorkSize);

                ImGuiID dockLeft = 0, dockRight = 0, dockCenter = dockspaceId;
                ImGui::DockBuilderSplitNode(dockCenter, ImGuiDir_Left, 0.21f, &dockLeft, &dockCenter);
                ImGui::DockBuilderSplitNode(dockCenter, ImGuiDir_Right, 0.33f, &dockRight, &dockCenter);

                ImGuiID dockLeftTop = 0, dockLeftBottom = 0;
                ImGui::DockBuilderSplitNode(dockLeft, ImGuiDir_Down, 0.40f, &dockLeftBottom, &dockLeftTop);

                ImGui::DockBuilderDockWindow("Scene Hierarchy", dockLeftTop);
                ImGui::DockBuilderDockWindow("Project", dockLeftBottom);
                ImGui::DockBuilderDockWindow("Lighting Simulation", dockRight);
                ImGui::DockBuilderDockWindow("Inspector", dockRight);
                ImGui::DockBuilderDockWindow("Buffer Preview", dockRight);
                ImGui::DockBuilderFinish(dockspaceId);
            }
            ImGui::DockSpaceOverViewport(dockspaceId, vp, ImGuiDockNodeFlags_PassthruCentralNode);

            // 中央 3D ビューポート左上（ヒエラルキーのすぐ右隣）に Unity 風 Gizmo アイコンバーを表示
            if (ImGuiDockNode* centralNode = ImGui::DockBuilderGetCentralNode(dockspaceId)) {
                ImGui::SetNextWindowPos(ImVec2(centralNode->Pos.x + 10.0f, centralNode->Pos.y + 10.0f), ImGuiCond_Always);
                ImGui::SetNextWindowBgAlpha(0.72f);
                constexpr ImGuiWindowFlags kOverlayFlags =
                    ImGuiWindowFlags_NoDecoration |
                    ImGuiWindowFlags_AlwaysAutoResize |
                    ImGuiWindowFlags_NoSavedSettings |
                    ImGuiWindowFlags_NoFocusOnAppearing |
                    ImGuiWindowFlags_NoNav |
                    ImGuiWindowFlags_NoMove |
                    ImGuiWindowFlags_NoDocking;
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(5.0f, 5.0f));
                ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0f);
                if (ImGui::Begin("##ViewportGizmoBar", nullptr, kOverlayFlags)) {
                    auto drawGizmoIconBtn = [&](const char* id, int kind, bool active, const char* tip) -> bool {
                        constexpr float kSz = 26.0f;
                        const ImVec2 pos = ImGui::GetCursorScreenPos();
                        const bool clicked = ImGui::InvisibleButton(id, ImVec2(kSz, kSz));
                        const bool hovered = ImGui::IsItemHovered();
                        ImDrawList* dl = ImGui::GetWindowDrawList();
                        const ImU32 bgCol = active
                            ? IM_COL32(55, 115, 190, 235)
                            : (hovered ? IM_COL32(65, 72, 85, 210) : IM_COL32(36, 40, 48, 180));
                        dl->AddRectFilled(pos, ImVec2(pos.x + kSz, pos.y + kSz), bgCol, 4.0f);

                        const ImVec2 c(pos.x + kSz * 0.5f, pos.y + kSz * 0.5f);
                        const ImU32 fg = active ? IM_COL32(255, 255, 255, 255) : IM_COL32(210, 216, 226, 240);
                        if (kind == 0) {
                            // Move (4方向十字矢印)
                            dl->AddLine(ImVec2(c.x - 8, c.y), ImVec2(c.x + 8, c.y), fg, 1.6f);
                            dl->AddLine(ImVec2(c.x, c.y - 8), ImVec2(c.x, c.y + 8), fg, 1.6f);
                            dl->AddTriangleFilled(ImVec2(c.x, c.y - 10), ImVec2(c.x - 3, c.y - 6), ImVec2(c.x + 3, c.y - 6), fg);
                            dl->AddTriangleFilled(ImVec2(c.x, c.y + 10), ImVec2(c.x - 3, c.y + 6), ImVec2(c.x + 3, c.y + 6), fg);
                            dl->AddTriangleFilled(ImVec2(c.x - 10, c.y), ImVec2(c.x - 6, c.y - 3), ImVec2(c.x - 6, c.y + 3), fg);
                            dl->AddTriangleFilled(ImVec2(c.x + 10, c.y), ImVec2(c.x + 6, c.y - 3), ImVec2(c.x + 6, c.y + 3), fg);
                        } else if (kind == 1) {
                            // Rotate (円弧 + 矢印)
                            dl->AddCircle(c, 7.5f, fg, 20, 1.6f);
                            dl->AddTriangleFilled(ImVec2(c.x + 7.5f, c.y - 4.0f), ImVec2(c.x + 4.0f, c.y), ImVec2(c.x + 10.5f, c.y), fg);
                        } else if (kind == 2) {
                            // Scale (枠 + 対角拡大矢印)
                            dl->AddRect(ImVec2(c.x - 7, c.y - 7), ImVec2(c.x + 7, c.y + 7), fg, 1.0f, 0, 1.5f);
                            dl->AddRectFilled(ImVec2(c.x - 5, c.y + 1), ImVec2(c.x - 1, c.y + 5), fg);
                            dl->AddLine(ImVec2(c.x - 1, c.y + 1), ImVec2(c.x + 5, c.y - 5), fg, 1.5f);
                            dl->AddTriangleFilled(ImVec2(c.x + 6, c.y - 6), ImVec2(c.x + 2, c.y - 5), ImVec2(c.x + 5, c.y - 2), fg);
                        } else if (kind == 3) {
                            // Local (立方体) / World (地球儀)
                            if (editorState.gizmoMode == ImGuizmo::LOCAL) {
                                dl->AddRect(ImVec2(c.x - 6, c.y - 4), ImVec2(c.x + 4, c.y + 6), fg, 0.0f, 0, 1.4f);
                                dl->AddRect(ImVec2(c.x - 2, c.y - 7), ImVec2(c.x + 7, c.y + 2), fg, 0.0f, 0, 1.4f);
                            } else {
                                dl->AddCircle(c, 7.5f, fg, 16, 1.4f);
                                dl->AddLine(ImVec2(c.x - 7.5f, c.y), ImVec2(c.x + 7.5f, c.y), fg, 1.2f);
                                dl->AddLine(ImVec2(c.x, c.y - 7.5f), ImVec2(c.x, c.y + 7.5f), fg, 1.2f);
                            }
                        }
                        if (hovered) {
                            ImGui::SetTooltip("%s", tip);
                        }
                        return clicked;
                    };

                    if (drawGizmoIconBtn("##GizmoMove", 0, editorState.gizmoOp == ImGuizmo::TRANSLATE, "Move [1]")) {
                        editorState.gizmoOp = ImGuizmo::TRANSLATE;
                    }
                    ImGui::SameLine(0.0f, 4.0f);
                    if (drawGizmoIconBtn("##GizmoRot", 1, editorState.gizmoOp == ImGuizmo::ROTATE, "Rotate [2]")) {
                        editorState.gizmoOp = ImGuizmo::ROTATE;
                    }
                    ImGui::SameLine(0.0f, 4.0f);
                    if (drawGizmoIconBtn("##GizmoScl", 2, editorState.gizmoOp == ImGuizmo::SCALE, "Scale [3]")) {
                        editorState.gizmoOp = ImGuizmo::SCALE;
                    }
                    ImGui::SameLine(0.0f, 8.0f);
                    const bool isLocal = (editorState.gizmoMode == ImGuizmo::LOCAL);
                    if (drawGizmoIconBtn("##GizmoSpace", 3, false, isLocal ? "Space: Local (Click to World)" : "Space: World (Click to Local)")) {
                        editorState.gizmoMode = isLocal ? ImGuizmo::WORLD : ImGuizmo::LOCAL;
                    }
                }
                ImGui::End();
                ImGui::PopStyleVar(2);
            }
        }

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

        // グローバル Windows ショートカット (テキスト入力中でも有効)
        if (io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
            saveCurrentScene();
        } else if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
            saveSceneAs();
        } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) {
            requestOpenSceneDialog();
        }

        // エンティティ編集・Undo/Redo ショートカット (テキスト入力中は無効)
        if (!io.WantTextInput) {
            if (io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
                performUndo();
            } else if ((io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) ||
                       (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z, false))) {
                performRedo();
            } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false) && g_scene.IsValid(editorState.selectedEntity)) {
                const EntityId copyId = g_scene.DuplicateEntity(editorState.selectedEntity);
                if (copyId != kInvalidEntity) {
                    editorState.selectedEntity = copyId;
                    showBanner("Duplicated Entity");
                }
            } else if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) && g_scene.IsValid(editorState.selectedEntity)) {
                const bool isProtected = (editorState.selectedEntity == editorState.floorId ||
                                          editorState.selectedEntity == editorState.sunId);
                if (!isProtected) {
                    g_scene.DestroyEntity(editorState.selectedEntity);
                    editorState.selectedEntity = editorState.mainObjId;
                    showBanner("Deleted Entity");
                }
            } else if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false) && g_scene.IsValid(editorState.selectedEntity)) {
                if (const auto* tr = g_scene.GetTransform(editorState.selectedEntity)) {
                    editorState.cameraTarget = { tr->worldMatrix._41, tr->worldMatrix._42, tr->worldMatrix._43 };
                }
            }
        }

        if (!io.WantCaptureKeyboard && !io.KeyCtrl) {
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

        // 未保存変更の確認モーダルダイアログ
        if (editorState.pendingDiscardAction != EditorState::PendingDiscardAction::None) {
            ImGui::OpenPopup("Unsaved Changes");
        }
        if (ImGui::BeginPopupModal("Unsaved Changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("現在のシーン '%s' に未保存の変更があります。", editorState.currentSceneName.c_str());
            ImGui::Text("変更を保存しますか？");
            ImGui::Separator();

            auto executePending = [&]() {
                const auto action = editorState.pendingDiscardAction;
                editorState.pendingDiscardAction = EditorState::PendingDiscardAction::None;
                if (action == EditorState::PendingDiscardAction::ExitApp) {
                    DestroyWindow(hwnd);
                } else if (action == EditorState::PendingDiscardAction::OpenSceneDialog) {
                    openSceneDialog();
                } else if (action == EditorState::PendingDiscardAction::OpenScenePath) {
                    std::string err;
                    const auto p = JsonUtil::Utf8ToPath(editorState.pendingOpenScenePath);
                    if (SceneSerializer::LoadScene(p, g_scene, g_renderCtx, passes, editorState, err)) {
                        editorState.modelError.clear();
                        showBanner("Loaded: " + JsonUtil::PathToUtf8(p.filename()));
                    } else {
                        editorState.modelError = err;
                    }
                    editorState.pendingOpenScenePath.clear();
                }
                ImGui::CloseCurrentPopup();
            };

            if (ImGui::Button("Save", ImVec2(100, 0))) {
                if (saveCurrentScene()) {
                    executePending();
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Don't Save", ImVec2(100, 0))) {
                executePending();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(100, 0))) {
                editorState.pendingDiscardAction = EditorState::PendingDiscardAction::None;
                editorState.pendingOpenScenePath.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        if (editorState.resetUndoHistory) {
            editorState.resetUndoHistory  = false;
            editorState.markSavedSnapshot = false;
            undoHistory.Reset(SceneSerializer::BuildSceneJson(g_scene, g_renderCtx, passes, editorState, true));
        } else {
            if (!ImGuizmo::IsUsing() && !ImGui::IsAnyItemActive()) {
                undoHistory.RecordIfChanged(SceneSerializer::BuildSceneJson(g_scene, g_renderCtx, passes, editorState, true));
            }
            if (editorState.markSavedSnapshot) {
                editorState.markSavedSnapshot = false;
                undoHistory.MarkSaved(SceneSerializer::BuildSceneJson(g_scene, g_renderCtx, passes, editorState, true));
            }
        }
        editorState.isDirty = undoHistory.IsDirty();

        // ウィンドウタイトルへシーン名と未保存マーク (*) を反映
        static std::string s_lastTitle;
        const std::string titleUtf8 = "LightingSimulation (DX11) - " +
            (editorState.currentSceneName.empty() ? std::string("default") : editorState.currentSceneName) +
            (editorState.isDirty ? " *" : "");
        if (titleUtf8 != s_lastTitle) {
            s_lastTitle = titleUtf8;
            const std::wstring titleW = JsonUtil::Utf8ToPath(titleUtf8).wstring();
            SetWindowTextW(hwnd, titleW.c_str());
        }

        ImGui::Render();

        // アニメーション更新 & ライト同期
        g_scene.UpdateAnimations(io.DeltaTime);
        g_scene.SyncLightsToContext(g_renderCtx);

        // パイプライン実行 (GPU プロファイリング付き)
        gpuProfiler.BeginFrame(g_dx11.context.Get());
        auto runProfiledPass = [&](RenderPass& pass) {
            gpuProfiler.BeginPass(g_dx11.context.Get(), pass.GetName());
            pass.Execute(g_renderCtx);
            gpuProfiler.EndPass(g_dx11.context.Get());
        };
        runProfiledPass(shadowPass);
        runProfiledPass(gbufferPass);
        runProfiledPass(ssaoPass);
        runProfiledPass(lightingPass);
        runProfiledPass(forwardTransparentPass);
        runProfiledPass(ssrPass);
        runProfiledPass(volumetricFogPass);
        runProfiledPass(edgeRimPass);
        runProfiledPass(bloomPass);
        runProfiledPass(toneMapPass);
        runProfiledPass(smaaPass);
        gpuProfiler.EndFrame(g_dx11.context.Get());
        g_renderCtx.gpuTimings = gpuProfiler.GetResults();
        g_renderCtx.totalGpuMs = gpuProfiler.GetTotalGpuMs();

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
