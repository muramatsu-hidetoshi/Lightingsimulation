#include "SSAOPass.h"
#include "../Graphics/RenderContext.h"
#include "../Graphics/Dx11Helpers.h"
#include <random>
#include <cmath>

using namespace DirectX;

bool SSAOPass::Initialize(ID3D11Device* device) {
    if (!m_vs.InitVertexShader(device, "shaders/SSAO.hlsl", "VSMain") ||
        !m_psSsao.InitPixelShader(device, "shaders/SSAO.hlsl", "PSSsao") ||
        !m_psBlur.InitPixelShader(device, "shaders/SSAO.hlsl", "PSBlur")) {
        return false;
    }

    if (!Dx11Helpers::CreateDynamicConstantBuffer<SsaoCB>(device, m_constantBuffer) ||
        !CreateKernelAndNoise(device)) {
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

    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    if (FAILED(device->CreateSamplerState(&sampDesc, &m_pointWrapSampler))) {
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

bool SSAOPass::CreateKernelAndNoise(ID3D11Device* device) {
    std::mt19937 rng(42);
    std::uniform_real_distribution<float> dist01(0.0f, 1.0f);
    std::uniform_real_distribution<float> distNeg11(-1.0f, 1.0f);

    for (UINT i = 0; i < 16; ++i) {
        XMVECTOR sample = XMVectorSet(distNeg11(rng), distNeg11(rng), dist01(rng), 0.0f);
        sample = XMVector3Normalize(sample);
        sample = XMVectorScale(sample, dist01(rng));

        // 中心付近にサンプルを集中させる加速補間
        float scale = static_cast<float>(i) / 16.0f;
        scale = 0.1f + (scale * scale) * 0.9f;
        sample = XMVectorScale(sample, scale);

        XMStoreFloat4(&m_kernel[i], sample);
    }

    std::array<XMFLOAT4, 16> noiseData{};
    for (auto& n : noiseData) {
        n = { distNeg11(rng), distNeg11(rng), 0.0f, 0.0f };
    }

    D3D11_TEXTURE2D_DESC texDesc{};
    texDesc.Width            = 4;
    texDesc.Height           = 4;
    texDesc.MipLevels        = 1;
    texDesc.ArraySize        = 1;
    texDesc.Format           = DXGI_FORMAT_R32G32B32A32_FLOAT;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage            = D3D11_USAGE_IMMUTABLE;
    texDesc.BindFlags        = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData{};
    initData.pSysMem     = noiseData.data();
    initData.SysMemPitch = sizeof(XMFLOAT4) * 4;

    if (FAILED(device->CreateTexture2D(&texDesc, &initData, &m_noiseTexture))) {
        return false;
    }
    return SUCCEEDED(device->CreateShaderResourceView(m_noiseTexture.Get(), nullptr, &m_noiseSrv));
}

void SSAOPass::UpdateShaders(ID3D11Device* device) {
    m_vs.Update(device);
    m_psSsao.Update(device);
    m_psBlur.Update(device);
}

void SSAOPass::Execute(RenderContext& ctx) {
    ctx.ssaoEnabled = enabled;
    if (!ctx.context || !ctx.ssaoBlurred.GetRtv()) {
        return;
    }

    ID3D11DeviceContext* context = ctx.context;
    if (!enabled) {
        constexpr float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        context->ClearRenderTargetView(ctx.ssaoBlurred.GetRtv(), white);
        ctx.ClearBindings();
        return;
    }

    D3D11_VIEWPORT vp{};
    vp.Width    = static_cast<float>(ctx.width);
    vp.Height   = static_cast<float>(ctx.height);
    vp.MaxDepth = 1.0f;
    context->RSSetViewports(1, &vp);
    context->RSSetState(m_rasterizerState.Get());
    context->OMSetDepthStencilState(m_depthStencilState.Get(), 0);

    SsaoCB cb{};
    cb.view = ctx.view;
    cb.proj = ctx.proj;
    XMStoreFloat4x4(&cb.invProj, XMMatrixInverse(nullptr, XMLoadFloat4x4(&ctx.proj)));
    std::memcpy(cb.samples, m_kernel.data(), sizeof(cb.samples));
    cb.noiseScale = { static_cast<float>(ctx.width) / 4.0f, static_cast<float>(ctx.height) / 4.0f };
    cb.radius     = ctx.ssaoRadius;
    cb.bias       = ctx.ssaoBias;
    cb.power      = ctx.ssaoPower;
    Dx11Helpers::UpdateConstantBuffer(context, m_constantBuffer.Get(), cb);

    ID3D11Buffer* psCB = m_constantBuffer.Get();
    context->PSSetConstantBuffers(0, 1, &psCB);

    ID3D11SamplerState* samplers[2] = { m_pointClampSampler.Get(), m_pointWrapSampler.Get() };
    context->PSSetSamplers(0, 2, samplers);
    context->VSSetShader(m_vs.GetVertexShader(), nullptr, 0);

    // 1. 生 SSAO 出力
    ID3D11RenderTargetView* rawRtv = ctx.ssaoRaw.GetRtv();
    context->OMSetRenderTargets(1, &rawRtv, nullptr);
    ID3D11ShaderResourceView* ssaoSrvs[3] = {
        ctx.depth.GetSrv(),
        ctx.rt1NormalRoughness.GetSrv(),
        m_noiseSrv.Get(),
    };
    context->PSSetShaderResources(0, 3, ssaoSrvs);
    context->PSSetShader(m_psSsao.GetPixelShader(), nullptr, 0);
    Dx11Helpers::DrawFullscreenTriangle(context);
    ctx.ClearBindings();

    // 2. Bilateral Blur 出力
    ID3D11RenderTargetView* blurRtv = ctx.ssaoBlurred.GetRtv();
    context->OMSetRenderTargets(1, &blurRtv, nullptr);
    ID3D11ShaderResourceView* blurSrvs[4] = {
        ctx.depth.GetSrv(),
        ctx.rt1NormalRoughness.GetSrv(),
        nullptr,
        ctx.ssaoRaw.GetSrv(),
    };
    context->PSSetShaderResources(0, 4, blurSrvs);
    context->PSSetShader(m_psBlur.GetPixelShader(), nullptr, 0);
    Dx11Helpers::DrawFullscreenTriangle(context);
    ctx.ClearBindings();
}
