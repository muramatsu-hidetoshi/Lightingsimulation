#include "SMAAPass.h"
#include "../Graphics/RenderContext.h"
#include "../Graphics/Dx11Helpers.h"

using namespace DirectX;

bool SMAAPass::Initialize(ID3D11Device* device) {
    if (!m_vs.InitVertexShader(device, "shaders/SMAA.hlsl", "VSMain") ||
        !m_psEdges.InitPixelShader(device, "shaders/SMAA.hlsl", "PSEdgeDetection") ||
        !m_psWeights.InitPixelShader(device, "shaders/SMAA.hlsl", "PSBlendingWeight") ||
        !m_psBlend.InitPixelShader(device, "shaders/SMAA.hlsl", "PSNeighborhoodBlending")) {
        return false;
    }

    if (!Dx11Helpers::CreateDynamicConstantBuffer<SMAACB>(device, m_constantBuffer)) {
        return false;
    }

    D3D11_SAMPLER_DESC linDesc{};
    linDesc.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    linDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    linDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    linDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    if (FAILED(device->CreateSamplerState(&linDesc, &m_linearClampSampler))) {
        return false;
    }

    D3D11_SAMPLER_DESC ptDesc{};
    ptDesc.Filter   = D3D11_FILTER_MIN_MAG_MIP_POINT;
    ptDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    ptDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    ptDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    if (FAILED(device->CreateSamplerState(&ptDesc, &m_pointClampSampler))) {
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

void SMAAPass::UpdateShaders(ID3D11Device* device) {
    m_vs.Update(device);
    m_psEdges.Update(device);
    m_psWeights.Update(device);
    m_psBlend.Update(device);
}

void SMAAPass::Execute(RenderContext& ctx) {
    if (!enabled || !ctx.smaaEnabled || !ctx.context || !ctx.backBufferRtv || ctx.width == 0 || ctx.height == 0) {
        return;
    }

    ID3D11DeviceContext* context = ctx.context;

    D3D11_VIEWPORT vp{};
    vp.Width    = static_cast<float>(ctx.width);
    vp.Height   = static_cast<float>(ctx.height);
    vp.MaxDepth = 1.0f;
    context->RSSetViewports(1, &vp);
    context->RSSetState(m_rasterizerState.Get());
    context->OMSetDepthStencilState(m_depthStencilState.Get(), 0);
    context->VSSetShader(m_vs.GetVertexShader(), nullptr, 0);

    SMAACB cb{};
    cb.texelSize      = { 1.0f / static_cast<float>(ctx.width), 1.0f / static_cast<float>(ctx.height) };
    cb.threshold      = ctx.smaaThreshold;
    cb.maxSearchSteps = ctx.smaaMaxSearchSteps;
    cb.debugView      = ctx.smaaDebugView;
    Dx11Helpers::UpdateConstantBuffer(context, m_constantBuffer.Get(), cb);

    ID3D11Buffer*       psCB        = m_constantBuffer.Get();
    ID3D11SamplerState* samplers[2] = { m_linearClampSampler.Get(), m_pointClampSampler.Get() };
    context->PSSetConstantBuffers(0, 1, &psCB);
    context->PSSetSamplers(0, 2, samplers);

    auto runSubPass = [&](ID3D11PixelShader* ps, ID3D11RenderTargetView* rtv, ID3D11ShaderResourceView* srv0, ID3D11ShaderResourceView* srv1, ID3D11ShaderResourceView* srv2) {
        context->OMSetRenderTargets(1, &rtv, nullptr);
        ID3D11ShaderResourceView* srvs[3] = { srv0, srv1, srv2 };
        context->PSSetShaderResources(0, 3, srvs);
        context->PSSetShader(ps, nullptr, 0);
        Dx11Helpers::DrawFullscreenTriangle(context);
        ctx.ClearBindings();
    };

    // 1. Edge Detection (ldrColor -> smaaEdges)
    runSubPass(m_psEdges.GetPixelShader(), ctx.smaaEdges.GetRtv(), ctx.ldrColor.GetSrv(), nullptr, nullptr);

    // 2. Blending Weight Calculation (smaaEdges -> smaaWeights)
    runSubPass(m_psWeights.GetPixelShader(), ctx.smaaWeights.GetRtv(), nullptr, ctx.smaaEdges.GetSrv(), nullptr);

    // 3. Neighborhood Blending (ldrColor + smaaEdges + smaaWeights -> backBufferRtv)
    runSubPass(m_psBlend.GetPixelShader(), ctx.backBufferRtv, ctx.ldrColor.GetSrv(), ctx.smaaEdges.GetSrv(), ctx.smaaWeights.GetSrv());
}
