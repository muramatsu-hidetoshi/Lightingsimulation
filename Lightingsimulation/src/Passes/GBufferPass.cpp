#include "GBufferPass.h"
#include "../Graphics/RenderContext.h"
#include "../Graphics/Dx11Helpers.h"

using namespace DirectX;

bool GBufferPass::Initialize(ID3D11Device* device) {
    if (!m_vs.InitVertexShader(device, "shaders/GBuffer.hlsl", "VSMain")) {
        return false;
    }
    if (!m_ps.InitPixelShader(device, "shaders/GBuffer.hlsl", "PSMain")) {
        return false;
    }

    constexpr D3D11_INPUT_ELEMENT_DESC inputLayoutDesc[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Vertex, position), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Vertex, normal),   D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, offsetof(Vertex, uv),       D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };

    ID3DBlob* vsBytecode = m_vs.GetBytecode();
    if (FAILED(device->CreateInputLayout(
        inputLayoutDesc,
        _countof(inputLayoutDesc),
        vsBytecode->GetBufferPointer(),
        vsBytecode->GetBufferSize(),
        &m_inputLayout
    ))) {
        return false;
    }

    if (!Dx11Helpers::CreateDynamicConstantBuffer<PerFrameCB>(device, m_perFrameCB) ||
        !Dx11Helpers::CreateDynamicConstantBuffer<PerObjectCB>(device, m_perObjectCB)) {
        return false;
    }

    D3D11_RASTERIZER_DESC rsDesc{};
    rsDesc.FillMode        = D3D11_FILL_SOLID;
    rsDesc.CullMode        = D3D11_CULL_BACK;
    rsDesc.DepthClipEnable = TRUE;
    if (FAILED(device->CreateRasterizerState(&rsDesc, &m_rasterizerState))) {
        return false;
    }

    D3D11_DEPTH_STENCIL_DESC dsDesc{};
    dsDesc.DepthEnable    = TRUE;
    dsDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dsDesc.DepthFunc      = D3D11_COMPARISON_LESS;
    if (FAILED(device->CreateDepthStencilState(&dsDesc, &m_depthStencilState))) {
        return false;
    }

    return true;
}

void GBufferPass::UpdateShaders(ID3D11Device* device) {
    m_vs.Update(device);
    m_ps.Update(device);
}

void GBufferPass::DrawMesh(
    ID3D11DeviceContext* context,
    const Mesh& mesh,
    const XMMATRIX& world,
    const XMFLOAT3& albedo,
    float metallic,
    float roughness,
    UINT materialId,
    UINT lightingId,
    UINT outlineMask,
    bool useChecker
) {
    PerObjectCB obj{};
    XMStoreFloat4x4(&obj.world, world);
    obj.albedoMetallic = { albedo.x, albedo.y, albedo.z, metallic };
    obj.roughness      = roughness;
    obj.materialId     = materialId;
    obj.lightingId     = lightingId;
    obj.outlineMask    = outlineMask;
    obj.useChecker     = useChecker ? 1u : 0u;
    Dx11Helpers::UpdateConstantBuffer(context, m_perObjectCB.Get(), obj);

    mesh.Draw(context);
}

void GBufferPass::Execute(RenderContext& ctx) {
    if (!enabled || !ctx.context) {
        return;
    }

    ID3D11DeviceContext* context = ctx.context;

    ID3D11RenderTargetView* rtvs[3] = {
        ctx.rt0AlbedoMetallic.GetRtv(),
        ctx.rt1NormalRoughness.GetRtv(),
        ctx.rt2Ids.GetRtv(),
    };
    ID3D11DepthStencilView* dsv = ctx.depth.GetDsv();

    constexpr float clearZero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    context->ClearRenderTargetView(rtvs[0], clearZero);
    context->ClearRenderTargetView(rtvs[1], clearZero);
    context->ClearRenderTargetView(rtvs[2], clearZero);
    context->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

    context->OMSetRenderTargets(3, rtvs, dsv);

    D3D11_VIEWPORT vp{};
    vp.Width    = static_cast<float>(ctx.width);
    vp.Height   = static_cast<float>(ctx.height);
    vp.MaxDepth = 1.0f;
    context->RSSetViewports(1, &vp);
    context->RSSetState(m_rasterizerState.Get());
    context->OMSetDepthStencilState(m_depthStencilState.Get(), 0);

    context->IASetInputLayout(m_inputLayout.Get());
    context->VSSetShader(m_vs.GetVertexShader(), nullptr, 0);
    context->PSSetShader(m_ps.GetPixelShader(), nullptr, 0);

    PerFrameCB frame{};
    XMMATRIX vpMat = XMLoadFloat4x4(&ctx.viewProj);
    XMStoreFloat4x4(&frame.viewProj, vpMat);
    Dx11Helpers::UpdateConstantBuffer(context, m_perFrameCB.Get(), frame);

    ID3D11Buffer* vsCBs[2] = { m_perFrameCB.Get(), m_perObjectCB.Get() };
    ID3D11Buffer* psCBs[1] = { m_perObjectCB.Get() };
    context->VSSetConstantBuffers(0, 2, vsCBs);
    context->PSSetConstantBuffers(1, 1, psCBs);

    // プリミティブ球体（半径 0.6f、y = 0.6 に配置して床の上に接地させる）
    if (ctx.sphereMesh) {
        DrawMesh(
            context,
            *ctx.sphereMesh,
            XMMatrixTranslation(0.0f, 0.6f, 0.0f),
            ctx.sphereAlbedo,
            ctx.sphereMetallic,
            ctx.sphereRoughness,
            1, // MaterialID
            1, // LightingID
            1, // OutlineMask
            false
        );
    }

    // 床平面（y = 0.0、チェッカー模様）
    if (ctx.planeMesh) {
        DrawMesh(
            context,
            *ctx.planeMesh,
            XMMatrixIdentity(),
            XMFLOAT3(0.45f, 0.45f, 0.48f),
            0.0f,
            ctx.planeRoughness,
            0,
            0,
            0,
            true
        );
    }

    ctx.ClearBindings();
}
