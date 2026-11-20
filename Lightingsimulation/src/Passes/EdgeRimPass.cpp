#include "EdgeRimPass.h"
#include "../Graphics/RenderContext.h"
#include "../Graphics/Dx11Helpers.h"

using namespace DirectX;

bool EdgeRimPass::Initialize(ID3D11Device* device) {
    if (!m_vs.InitVertexShader(device, "shaders/EdgeRim.hlsl", "VSMain") ||
        !m_ps.InitPixelShader(device, "shaders/EdgeRim.hlsl", "PSMain")) {
        return false;
    }

    if (!Dx11Helpers::CreateDynamicConstantBuffer<EdgeRimCB>(device, m_constantBuffer)) {
        return false;
    }

    D3D11_SAMPLER_DESC sampDesc{};
    sampDesc.Filter   = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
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

void EdgeRimPass::UpdateShaders(ID3D11Device* device) {
    m_vs.Update(device);
    m_ps.Update(device);
}

void EdgeRimPass::Execute(RenderContext& ctx) {
    if (!enabled || (!ctx.outlineEnabled && !ctx.rimEnabled) || !ctx.context) {
        return;
    }

    ID3D11DeviceContext* context = ctx.context;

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

    EdgeRimCB cb{};
    cb.view                   = ctx.view;
    XMStoreFloat4x4(&cb.invProj, XMMatrixInverse(nullptr, XMLoadFloat4x4(&ctx.proj)));
    cb.screenSize             = { static_cast<float>(ctx.width), static_cast<float>(ctx.height) };
    cb.outlineThickness       = ctx.outlineThickness;
    cb.outlineDepthThreshold  = ctx.outlineDepthThreshold;
    cb.outlineNormalThreshold = ctx.outlineNormalThreshold;
    cb.outlineEnabled         = ctx.outlineEnabled ? 1 : 0;
    cb.rimOffsetPx            = ctx.rimOffsetPx;
    cb.rimDepthThreshold      = ctx.rimDepthThreshold;
    cb.outlineColor           = ctx.outlineColor;
    cb.rimIntensity           = ctx.rimIntensity;
    cb.rimColor               = ctx.rimColor;
    cb.rimEnabled             = ctx.rimEnabled ? 1 : 0;
    cb.mainLightDir           = ctx.lightDir;
    Dx11Helpers::UpdateConstantBuffer(context, m_constantBuffer.Get(), cb);

    ID3D11Buffer* psCB = m_constantBuffer.Get();
    context->PSSetConstantBuffers(0, 1, &psCB);

    ID3D11ShaderResourceView* srvs[4] = {
        ctx.GetPreviousHDR().GetSrv(),
        ctx.depth.GetSrv(),
        ctx.rt1NormalRoughness.GetSrv(),
        ctx.rt2Ids.GetSrv(),
    };
    context->PSSetShaderResources(0, 4, srvs);

    ID3D11SamplerState* samp = m_pointClampSampler.Get();
    context->PSSetSamplers(0, 1, &samp);

    context->VSSetShader(m_vs.GetVertexShader(), nullptr, 0);
    context->PSSetShader(m_ps.GetPixelShader(), nullptr, 0);
    Dx11Helpers::DrawFullscreenTriangle(context);

    ctx.ClearBindings();
}
