#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <vector>

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"

#include "Graphics/RenderContext.h"
#include "Graphics/Mesh.h"
#include "Passes/ShadowPass.h"
#include "Passes/GBufferPass.h"
#include "Passes/SSAOPass.h"
#include "Passes/LightingPass.h"
#include "Passes/ToneMapPass.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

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
    if (!sphereMesh.IsValid() || !planeMesh.IsValid()) {
        MessageBoxW(hwnd, L"メッシュの初期化に失敗しました。", L"Error", MB_OK | MB_ICONERROR);
        return -1;
    }
    g_renderCtx.sphereMesh = &sphereMesh;
    g_renderCtx.planeMesh  = &planeMesh;

    ShadowPass   shadowPass;
    GBufferPass  gbufferPass;
    SSAOPass     ssaoPass;
    LightingPass lightingPass;
    ToneMapPass  toneMapPass;
    if (!shadowPass.Initialize(g_dx11.device.Get()) ||
        !gbufferPass.Initialize(g_dx11.device.Get()) ||
        !ssaoPass.Initialize(g_dx11.device.Get()) ||
        !lightingPass.Initialize(g_dx11.device.Get(), g_dx11.context.Get()) ||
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

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_dx11.device.Get(), g_dx11.context.Get());

    ShowWindow(hwnd, nCmdShow);

    XMFLOAT3 cameraTarget{ 0.0f, 0.6f, 0.0f };
    float    cameraYaw      = 0.45f;
    float    cameraPitch    = 0.30f;
    float    cameraDistance = 6.0f;
    float    lightYaw       = -0.6f;
    float    lightPitch     = 0.7f;

    // 初期ライト構成（Directional + Point + Spot）
    {
        LightData sun{};
        sun.type        = static_cast<uint32_t>(LightType::Directional);
        sun.color       = { 1.0f, 0.96f, 0.90f };
        sun.intensity   = 2.8f;
        sun.shadowIndex = 0;
        g_renderCtx.lights.push_back(sun);

        LightData pt{};
        pt.type      = static_cast<uint32_t>(LightType::Point);
        pt.position  = { -1.8f, 1.3f, -1.2f };
        pt.color     = { 1.0f, 0.55f, 0.25f };
        pt.intensity = 6.0f;
        pt.range     = 8.0f;
        g_renderCtx.lights.push_back(pt);

        LightData spot{};
        spot.type      = static_cast<uint32_t>(LightType::Spot);
        spot.position  = { 2.0f, 2.5f, 1.8f };
        spot.direction = { -0.55f, -0.58f, -0.60f };
        spot.color     = { 0.35f, 0.75f, 1.0f };
        spot.intensity = 10.0f;
        spot.range     = 12.0f;
        spot.innerCos  = std::cos(XMConvertToRadians(18.0f));
        spot.outerCos  = std::cos(XMConvertToRadians(32.0f));
        g_renderCtx.lights.push_back(spot);
    }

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

        g_renderCtx.lightDir = {
            std::cos(lightPitch) * std::sin(lightYaw),
            -std::sin(lightPitch),
            std::cos(lightPitch) * std::cos(lightYaw)
        };
        if (!g_renderCtx.lights.empty() && g_renderCtx.lights[0].type == static_cast<uint32_t>(LightType::Directional)) {
            g_renderCtx.lights[0].direction = g_renderCtx.lightDir;
        }

        // コントロールパネル
        ImGui::Begin("Lighting Simulation");
        ImGui::Text("FPS: %.1f (%.3f ms)", io.Framerate, 1000.0f / (io.Framerate > 0.0f ? io.Framerate : 1.0f));
        ImGui::Separator();

        const char* viewItems[] = { "Final (ToneMapped)", "Albedo", "Normal", "Roughness", "Metallic", "Depth", "Shadow Map", "SSAO" };
        int viewIndex = static_cast<int>(g_renderCtx.debugView);
        if (ImGui::Combo("View Mode", &viewIndex, viewItems, IM_ARRAYSIZE(viewItems))) {
            g_renderCtx.debugView = static_cast<DebugViewMode>(viewIndex);
        }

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

        if (ImGui::CollapsingHeader("Sphere Material (PBR)", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::ColorEdit3("Albedo", &g_renderCtx.sphereAlbedo.x);
            ImGui::SliderFloat("Metallic", &g_renderCtx.sphereMetallic, 0.0f, 1.0f);
            ImGui::SliderFloat("Roughness", &g_renderCtx.sphereRoughness, 0.04f, 1.0f);
        }

        if (ImGui::CollapsingHeader("2.5D Cel-Look Fusion", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (ImGui::Button("Pure PBR")) { g_renderCtx.toonBlend = 0.0f; }
            ImGui::SameLine();
            if (ImGui::Button("Half 2.5D")) { g_renderCtx.toonBlend = 0.5f; }
            ImGui::SameLine();
            if (ImGui::Button("Full 2.5D")) { g_renderCtx.toonBlend = 1.0f; }

            ImGui::SliderFloat("Toon Blend", &g_renderCtx.toonBlend, 0.0f, 1.0f);
            ImGui::SliderFloat("Threshold", &g_renderCtx.toonThreshold, 0.0f, 0.9f);
            ImGui::SliderFloat("Softness", &g_renderCtx.toonSoftness, 0.005f, 0.3f);
            ImGui::SliderFloat("Shadow Floor", &g_renderCtx.toonShadowFloor, 0.0f, 0.8f);
            ImGui::SliderFloat("Indirect Sat", &g_renderCtx.toonIndirectSat, 0.5f, 2.5f);
            ImGui::SliderFloat("Chara Pitch Scale", &g_renderCtx.charaLightPitchScale, 0.0f, 1.0f);
            ImGui::ColorEdit3("Shadow Tint", &g_renderCtx.toonShadowTint.x);
        }

        if (ImGui::CollapsingHeader("IBL & Environment", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::SliderFloat("IBL Intensity", &g_renderCtx.iblIntensity, 0.0f, 3.0f);
            ImGui::Checkbox("Show Skybox", &g_renderCtx.drawSkybox);
            ImGui::SliderFloat("Exposure", &toneMapPass.exposure, 0.1f, 4.0f);
        }

        if (ImGui::CollapsingHeader("Lights (StructuredBuffer)", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (g_renderCtx.lights.size() < LightingPass::kMaxLights) {
                if (ImGui::Button("+ Point Light")) {
                    LightData pt{};
                    pt.type      = static_cast<uint32_t>(LightType::Point);
                    pt.position  = { 1.5f, 1.5f, -1.5f };
                    pt.color     = { 1.0f, 0.9f, 0.7f };
                    pt.intensity = 5.0f;
                    pt.range     = 8.0f;
                    g_renderCtx.lights.push_back(pt);
                }
                ImGui::SameLine();
                if (ImGui::Button("+ Spot Light")) {
                    LightData sp{};
                    sp.type      = static_cast<uint32_t>(LightType::Spot);
                    sp.position  = { -2.0f, 2.5f, 1.5f };
                    sp.direction = { 0.55f, -0.58f, -0.60f };
                    sp.color     = { 0.8f, 0.9f, 1.0f };
                    sp.intensity = 8.0f;
                    sp.range     = 12.0f;
                    sp.innerCos  = std::cos(XMConvertToRadians(18.0f));
                    sp.outerCos  = std::cos(XMConvertToRadians(32.0f));
                    g_renderCtx.lights.push_back(sp);
                }
            }

            const char* typeNames[] = { "Directional", "Point", "Spot" };
            int removeIdx = -1;
            for (size_t i = 0; i < g_renderCtx.lights.size(); ++i) {
                LightData& l = g_renderCtx.lights[i];
                ImGui::PushID(static_cast<int>(i));
                const char* label = (l.type < 3) ? typeNames[l.type] : "Light";
                if (ImGui::TreeNodeEx("Light", i == 0 ? ImGuiTreeNodeFlags_DefaultOpen : 0, "Light %zu (%s)", i, label)) {
                    if (i == 0 && l.type == static_cast<uint32_t>(LightType::Directional)) {
                        ImGui::SliderFloat("Yaw", &lightYaw, -XM_PI, XM_PI);
                        ImGui::SliderFloat("Pitch", &lightPitch, 0.05f, XM_PIDIV2 - 0.05f);
                    } else {
                        int typeIdx = static_cast<int>(l.type);
                        if (ImGui::Combo("Type", &typeIdx, typeNames, 3)) {
                            l.type = static_cast<uint32_t>(typeIdx);
                        }
                        if (l.type != static_cast<uint32_t>(LightType::Directional)) {
                            ImGui::DragFloat3("Position", &l.position.x, 0.05f);
                            ImGui::SliderFloat("Range", &l.range, 0.5f, 30.0f);
                        }
                        if (l.type != static_cast<uint32_t>(LightType::Point)) {
                            ImGui::DragFloat3("Direction", &l.direction.x, 0.02f, -1.0f, 1.0f);
                        }
                    }
                    ImGui::ColorEdit3("Color", &l.color.x);
                    ImGui::SliderFloat("Intensity", &l.intensity, 0.0f, 20.0f);
                    if (i > 0 && ImGui::Button("Remove")) {
                        removeIdx = static_cast<int>(i);
                    }
                    ImGui::TreePop();
                }
                ImGui::PopID();
            }
            if (removeIdx >= 0) {
                g_renderCtx.lights.erase(g_renderCtx.lights.begin() + removeIdx);
            }
        }

        if (ImGui::CollapsingHeader("Shadow", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Checkbox("Enable Shadow", &shadowPass.enabled);
            ImGui::Checkbox("PCF Soft Shadow (3x3)", &g_renderCtx.shadowPcf);
            ImGui::SliderFloat("Depth Bias", &g_renderCtx.shadowBias, 0.0f, 0.01f, "%.5f");
            ImGui::SliderFloat("Normal Bias", &g_renderCtx.shadowNormalBias, 0.0f, 0.1f, "%.4f");
        }

        if (ImGui::CollapsingHeader("SSAO", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Checkbox("Enable SSAO", &ssaoPass.enabled);
            ImGui::SliderFloat("Radius", &g_renderCtx.ssaoRadius, 0.05f, 2.0f);
            ImGui::SliderFloat("Bias", &g_renderCtx.ssaoBias, 0.001f, 0.1f, "%.4f");
            ImGui::SliderFloat("Power", &g_renderCtx.ssaoPower, 0.5f, 4.0f);
        }

        if (ImGui::CollapsingHeader("Shader Hot-Reload", ImGuiTreeNodeFlags_DefaultOpen)) {
            std::vector<const ShaderHotReload*> shaders;
            for (const auto* s : shadowPass.GetShaders())   shaders.push_back(s);
            for (const auto* s : gbufferPass.GetShaders())  shaders.push_back(s);
            for (const auto* s : ssaoPass.GetShaders())     shaders.push_back(s);
            for (const auto* s : lightingPass.GetShaders()) shaders.push_back(s);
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

        ImGui::Render();

        // パイプライン実行
        shadowPass.Execute(g_renderCtx);
        gbufferPass.Execute(g_renderCtx);
        ssaoPass.Execute(g_renderCtx);
        lightingPass.Execute(g_renderCtx);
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
