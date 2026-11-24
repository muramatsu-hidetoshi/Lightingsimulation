#include "ToneMapPass.h"
#include "../Graphics/RenderContext.h"
#include "../Graphics/Dx11Helpers.h"

bool ToneMapPass::Initialize(ID3D11Device* device) {
    if (!m_vs.InitVertexShader(device, "shaders/ToneMap.hlsl", "VSMain")) {
        return false;
    }
    if (!m_ps.InitPixelShader(device, "shaders/ToneMap.hlsl", "PSMain")) {
        return false;
    }

    if (!Dx11Helpers::CreateDynamicConstantBuffer<ToneMapCB>(device, m_constantBuffer)) {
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

    D3D11_SAMPLER_DESC sampDesc{};
    sampDesc.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    if (FAILED(device->CreateSamplerState(&sampDesc, &m_linearClampSampler))) {
        return false;
    }

    return true;
}

void ToneMapPass::UpdateShaders(ID3D11Device* device) {
    m_vs.Update(device);
    m_ps.Update(device);
}

void ToneMapPass::Execute(RenderContext& ctx) {
    if (!enabled || !ctx.context || !ctx.backBufferRtv) {
        return;
    }

    ID3D11DeviceContext* context = ctx.context;

    ID3D11RenderTargetView* rtv = (ctx.smaaEnabled && ctx.ldrColor.GetRtv())
        ? ctx.ldrColor.GetRtv()
        : ctx.backBufferRtv;
    context->OMSetRenderTargets(1, &rtv, nullptr);

    D3D11_VIEWPORT vp{};
    vp.Width    = static_cast<float>(ctx.width);
    vp.Height   = static_cast<float>(ctx.height);
    vp.MaxDepth = 1.0f;
    context->RSSetViewports(1, &vp);
    context->RSSetState(m_rasterizerState.Get());
    context->OMSetDepthStencilState(m_depthStencilState.Get(), 0);

    ToneMapCB cb{};
    cb.debugViewMode       = static_cast<int>(ctx.debugView);
    cb.exposure            = exposure;
    cb.contrast            = ctx.gradeContrast;
    cb.saturation          = ctx.gradeSaturation;
    cb.colorTint           = ctx.gradeTint;
    cb.vignetteIntensity   = ctx.vignetteIntensity;
    cb.chromaticAberration = ctx.chromaticAberration;
    Dx11Helpers::UpdateConstantBuffer(context, m_constantBuffer.Get(), cb);

    ID3D11Buffer*       psCB = m_constantBuffer.Get();
    ID3D11SamplerState* samp = m_linearClampSampler.Get();
    context->PSSetConstantBuffers(0, 1, &psCB);
    context->PSSetSamplers(0, 1, &samp);

    ID3D11ShaderResourceView* srvs[6] = {
        ctx.GetCurrentHDR().GetSrv(),
        ctx.rt0AlbedoMetallic.GetSrv(),
        ctx.rt1NormalRoughness.GetSrv(),
        ctx.depth.GetSrv(),
        ctx.shadowMap.GetSrv(),
        ctx.ssaoBlurred.GetSrv(),
    };
    context->PSSetShaderResources(0, 6, srvs);

    context->VSSetShader(m_vs.GetVertexShader(), nullptr, 0);
    context->PSSetShader(m_ps.GetPixelShader(), nullptr, 0);
    Dx11Helpers::DrawFullscreenTriangle(context);

    ctx.ClearBindings();
}
