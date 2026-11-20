#include "SSRPass.h"
#include "../Graphics/RenderContext.h"
#include "../Graphics/Dx11Helpers.h"

using namespace DirectX;

bool SSRPass::Initialize(ID3D11Device* device) {
    if (!m_vs.InitVertexShader(device, "shaders/SSR.hlsl", "VSMain") ||
        !m_ps.InitPixelShader(device, "shaders/SSR.hlsl", "PSMain")) {
        return false;
    }

    if (!Dx11Helpers::CreateDynamicConstantBuffer<SsrCB>(device, m_constantBuffer)) {
        return false;
    }

    D3D11_SAMPLER_DESC sampDesc{};
    sampDesc.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    if (FAILED(device->CreateSamplerState(&sampDesc, &m_linearClampSampler))) {
        return false;
    }

    sampDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    if (FAILED(device->CreateSamplerState(&sampDesc, &m_pointClampSampler))) {
        return false;
    }

    D3D11_RASTERIZER_DESC rsDesc{};
    rsDesc.FillMode = D3D11_FILL_SOLID;
    rsDesc.CullMode = D3D11_CULL_NONE;
    if (FAILED(device->CreateRasterizerState(&rsDesc, &m_rasterizerState))) {
        return false;
    }

    D3D11_DEPTH_STENCIL_DESC dsDesc{};
    dsDesc.DepthEnable    = FALSE;
    dsDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    if (FAILED(device->CreateDepthStencilState(&dsDesc, &m_depthStencilState))) {
        return false;
    }

    return true;
}

void SSRPass::UpdateShaders(ID3D11Device* device) {
    m_vs.Update(device);
    m_ps.Update(device);
}

void SSRPass::Execute(RenderContext& ctx) {
    if (!enabled || !ctx.context) {
        return;
    }

    ID3D11DeviceContext* context = ctx.context;

    // Ping-Pong: Lighting 結果（Previous）を SRV で読み、Current へ書き込む
    ctx.SwapHDR();
    ID3D11RenderTargetView* rtv = ctx.GetCurrentHDR().GetRtv();
    context->OMSetRenderTargets(1, &rtv, nullptr);

    D3D11_VIEWPORT vp{};
    vp.Width    = static_cast<float>(ctx.width);
    vp.Height   = static_cast<float>(ctx.height);
    vp.MaxDepth = 1.0f;
    context->RSSetViewports(1, &vp);
    context->RSSetState(m_rasterizerState.Get());
    context->OMSetDepthStencilState(m_depthStencilState.Get(), 0);

    SsrCB cb{};
    cb.view         = ctx.view;
    cb.proj         = ctx.proj;
    XMStoreFloat4x4(&cb.invProj, XMMatrixInverse(nullptr, XMLoadFloat4x4(&ctx.proj)));
    cb.screenSize   = { static_cast<float>(ctx.width), static_cast<float>(ctx.height) };
    cb.maxDistance  = ctx.ssrMaxDistance;
    cb.stepSize     = ctx.ssrStepSize;
    cb.thickness    = ctx.ssrThickness;
    cb.maxRoughness = ctx.ssrMaxRoughness;
    cb.intensity    = ctx.ssrIntensity;
    Dx11Helpers::UpdateConstantBuffer(context, m_constantBuffer.Get(), cb);

    ID3D11Buffer* psCB = m_constantBuffer.Get();
    context->PSSetConstantBuffers(0, 1, &psCB);

    ID3D11ShaderResourceView* srvs[4] = {
        ctx.GetPreviousHDR().GetSrv(),
        ctx.depth.GetSrv(),
        ctx.rt1NormalRoughness.GetSrv(),
        ctx.rt0AlbedoMetallic.GetSrv(),
    };
    context->PSSetShaderResources(0, 4, srvs);

    ID3D11SamplerState* samplers[2] = { m_linearClampSampler.Get(), m_pointClampSampler.Get() };
    context->PSSetSamplers(0, 2, samplers);

    context->VSSetShader(m_vs.GetVertexShader(), nullptr, 0);
    context->PSSetShader(m_ps.GetPixelShader(), nullptr, 0);
    Dx11Helpers::DrawFullscreenTriangle(context);

    ctx.ClearBindings();
}
