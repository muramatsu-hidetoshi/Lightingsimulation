#include "BloomPass.h"
#include "../Graphics/RenderContext.h"
#include "../Graphics/Dx11Helpers.h"
#include <algorithm>

using namespace DirectX;

bool BloomPass::Initialize(ID3D11Device* device) {
    if (!m_vs.InitVertexShader(device, "shaders/Bloom.hlsl", "VSMain") ||
        !m_psDownsample.InitPixelShader(device, "shaders/Bloom.hlsl", "PSDownsample") ||
        !m_psBlurH.InitPixelShader(device, "shaders/Bloom.hlsl", "PSBlurH") ||
        !m_psBlurV.InitPixelShader(device, "shaders/Bloom.hlsl", "PSBlurV") ||
        !m_psComposite.InitPixelShader(device, "shaders/Bloom.hlsl", "PSComposite")) {
        return false;
    }

    if (!Dx11Helpers::CreateDynamicConstantBuffer<BloomCB>(device, m_constantBuffer)) {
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

void BloomPass::UpdateShaders(ID3D11Device* device) {
    m_vs.Update(device);
    m_psDownsample.Update(device);
    m_psBlurH.Update(device);
    m_psBlurV.Update(device);
    m_psComposite.Update(device);
}

void BloomPass::Execute(RenderContext& ctx) {
    if (!enabled || (ctx.bloomIntensity <= 0.0f && ctx.diffusionIntensity <= 0.0f) || !ctx.context) {
        return;
    }

    ID3D11DeviceContext* context = ctx.context;
    const UINT halfW = (std::max)(1u, ctx.width / 2);
    const UINT halfH = (std::max)(1u, ctx.height / 2);
    const UINT qtrW  = (std::max)(1u, ctx.width / 4);
    const UINT qtrH  = (std::max)(1u, ctx.height / 4);

    context->RSSetState(m_rasterizerState.Get());
    context->OMSetDepthStencilState(m_depthStencilState.Get(), 0);
    context->VSSetShader(m_vs.GetVertexShader(), nullptr, 0);

    ID3D11Buffer*       psCB = m_constantBuffer.Get();
    ID3D11SamplerState* samp = m_linearClampSampler.Get();
    context->PSSetConstantBuffers(0, 1, &psCB);
    context->PSSetSamplers(0, 1, &samp);

    auto runSubPass = [&](
        ID3D11PixelShader* ps,
        ID3D11RenderTargetView* rtv,
        UINT vpW,
        UINT vpH,
        ID3D11ShaderResourceView* srv0,
        ID3D11ShaderResourceView* srv1,
        float texelSrcW,
        float texelSrcH
    ) {
        D3D11_VIEWPORT vp{};
        vp.Width    = static_cast<float>(vpW);
        vp.Height   = static_cast<float>(vpH);
        vp.MaxDepth = 1.0f;
        context->RSSetViewports(1, &vp);
        context->OMSetRenderTargets(1, &rtv, nullptr);

        BloomCB cb{};
        cb.texelSize          = { 1.0f / static_cast<float>(texelSrcW), 1.0f / static_cast<float>(texelSrcH) };
        cb.threshold          = ctx.bloomThreshold;
        cb.bloomIntensity     = ctx.bloomIntensity;
        cb.diffusionIntensity = ctx.diffusionIntensity;
        Dx11Helpers::UpdateConstantBuffer(context, m_constantBuffer.Get(), cb);

        ID3D11ShaderResourceView* srvs[2] = { srv0, srv1 };
        context->PSSetShaderResources(0, 2, srvs);
        context->PSSetShader(ps, nullptr, 0);
        Dx11Helpers::DrawFullscreenTriangle(context);
        ctx.ClearBindings();
    };

    // 1. HDR -> 1/2
    runSubPass(
        m_psDownsample.GetPixelShader(),
        ctx.bloomHalf.GetRtv(), halfW, halfH,
        ctx.GetCurrentHDR().GetSrv(), nullptr,
        static_cast<float>(ctx.width), static_cast<float>(ctx.height)
    );

    // 2. 1/2 -> 1/4
    runSubPass(
        m_psDownsample.GetPixelShader(),
        ctx.bloomQuarterA.GetRtv(), qtrW, qtrH,
        ctx.bloomHalf.GetSrv(), nullptr,
        static_cast<float>(halfW), static_cast<float>(halfH)
    );

    // 3. 1/4 水平ブラー (A -> B)
    runSubPass(
        m_psBlurH.GetPixelShader(),
        ctx.bloomQuarterB.GetRtv(), qtrW, qtrH,
        ctx.bloomQuarterA.GetSrv(), nullptr,
        static_cast<float>(qtrW), static_cast<float>(qtrH)
    );

    // 4. 1/4 垂直ブラー (B -> A)
    runSubPass(
        m_psBlurV.GetPixelShader(),
        ctx.bloomQuarterA.GetRtv(), qtrW, qtrH,
        ctx.bloomQuarterB.GetSrv(), nullptr,
        static_cast<float>(qtrW), static_cast<float>(qtrH)
    );

    // 5. HDR Ping-Pong 合成
    ctx.SwapHDR();
    runSubPass(
        m_psComposite.GetPixelShader(),
        ctx.GetCurrentHDR().GetRtv(), ctx.width, ctx.height,
        ctx.GetPreviousHDR().GetSrv(), ctx.bloomQuarterA.GetSrv(),
        static_cast<float>(ctx.width), static_cast<float>(ctx.height)
    );
}
