#include "VolumetricFogPass.h"
#include "../Graphics/RenderContext.h"
#include "../Graphics/Dx11Helpers.h"
#include <algorithm>
#include <cstring>

using namespace DirectX;

bool VolumetricFogPass::Initialize(ID3D11Device* device) {
    if (!m_vs.InitVertexShader(device, "shaders/VolumetricFog.hlsl", "VSMain") ||
        !m_psRayMarch.InitPixelShader(device, "shaders/VolumetricFog.hlsl", "PSRayMarch") ||
        !m_psBlurH.InitPixelShader(device, "shaders/VolumetricFog.hlsl", "PSBlurH") ||
        !m_psBlurV.InitPixelShader(device, "shaders/VolumetricFog.hlsl", "PSBlurV") ||
        !m_psComposite.InitPixelShader(device, "shaders/VolumetricFog.hlsl", "PSComposite")) {
        return false;
    }

    if (!Dx11Helpers::CreateDynamicConstantBuffer<FogCB>(device, m_constantBuffer)) {
        return false;
    }

    D3D11_BUFFER_DESC lbDesc{};
    lbDesc.ByteWidth           = sizeof(LightData) * kMaxFogLights;
    lbDesc.Usage               = D3D11_USAGE_DYNAMIC;
    lbDesc.BindFlags           = D3D11_BIND_SHADER_RESOURCE;
    lbDesc.CPUAccessFlags      = D3D11_CPU_ACCESS_WRITE;
    lbDesc.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    lbDesc.StructureByteStride = sizeof(LightData);
    if (FAILED(device->CreateBuffer(&lbDesc, nullptr, &m_lightBuffer))) {
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format              = DXGI_FORMAT_UNKNOWN;
    srvDesc.ViewDimension       = D3D11_SRV_DIMENSION_BUFFER;
    srvDesc.Buffer.FirstElement = 0;
    srvDesc.Buffer.NumElements  = kMaxFogLights;
    if (FAILED(device->CreateShaderResourceView(m_lightBuffer.Get(), &srvDesc, &m_lightBufferSrv))) {
        return false;
    }

    D3D11_SAMPLER_DESC shadDesc{};
    shadDesc.Filter         = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    shadDesc.AddressU       = D3D11_TEXTURE_ADDRESS_BORDER;
    shadDesc.AddressV       = D3D11_TEXTURE_ADDRESS_BORDER;
    shadDesc.AddressW       = D3D11_TEXTURE_ADDRESS_BORDER;
    shadDesc.BorderColor[0] = 1.0f;
    shadDesc.BorderColor[1] = 1.0f;
    shadDesc.BorderColor[2] = 1.0f;
    shadDesc.BorderColor[3] = 1.0f;
    shadDesc.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    if (FAILED(device->CreateSamplerState(&shadDesc, &m_shadowSampler))) {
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

void VolumetricFogPass::UpdateShaders(ID3D11Device* device) {
    m_vs.Update(device);
    m_psRayMarch.Update(device);
    m_psBlurH.Update(device);
    m_psBlurV.Update(device);
    m_psComposite.Update(device);
}

void VolumetricFogPass::Execute(RenderContext& ctx) {
    if (!enabled || !ctx.fogEnabled || ctx.fogDensity <= 0.0f || !ctx.context) {
        return;
    }

    ID3D11DeviceContext* context = ctx.context;
    const UINT halfW = (std::max)(1u, ctx.width / 2);
    const UINT halfH = (std::max)(1u, ctx.height / 2);

    // シーンライト転送 & メイン太陽光色の取得
    const UINT lightCount = static_cast<UINT>((std::min)(ctx.lights.size(), static_cast<size_t>(kMaxFogLights)));
    if (lightCount > 0) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context->Map(m_lightBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            std::memcpy(mapped.pData, ctx.lights.data(), sizeof(LightData) * lightCount);
            context->Unmap(m_lightBuffer.Get(), 0);
        }
    }

    XMFLOAT3 sunColor{ 1.0f, 0.95f, 0.85f };
    for (const LightData& l : ctx.lights) {
        if (l.type == 0u) {
            sunColor = { l.color.x * l.intensity, l.color.y * l.intensity, l.color.z * l.intensity };
            break;
        }
    }

    context->RSSetState(m_rasterizerState.Get());
    context->OMSetDepthStencilState(m_depthStencilState.Get(), 0);
    context->VSSetShader(m_vs.GetVertexShader(), nullptr, 0);

    ID3D11Buffer*       psCB        = m_constantBuffer.Get();
    ID3D11SamplerState* samplers[2] = { m_shadowSampler.Get(), m_linearClampSampler.Get() };
    context->PSSetConstantBuffers(0, 1, &psCB);
    context->PSSetSamplers(0, 2, samplers);

    auto runSubPass = [&](
        ID3D11PixelShader* ps,
        ID3D11RenderTargetView* rtv,
        UINT vpW,
        UINT vpH,
        ID3D11ShaderResourceView* fogSrv,
        ID3D11ShaderResourceView* sceneSrv,
        UINT texelW,
        UINT texelH
    ) {
        D3D11_VIEWPORT vp{};
        vp.Width    = static_cast<float>(vpW);
        vp.Height   = static_cast<float>(vpH);
        vp.MaxDepth = 1.0f;
        context->RSSetViewports(1, &vp);
        context->OMSetRenderTargets(1, &rtv, nullptr);

        FogCB cb{};
        cb.invViewProj   = ctx.invViewProj;
        cb.lightViewProj = ctx.lightViewProj;
        for (size_t i = 0; i < RenderContext::kMaxShadowMaps; ++i) {
            cb.shadowViewProjs[i] = ctx.shadowViewProjs[i];
        }
        cb.cameraPos     = ctx.cameraPos;
        cb.density       = ctx.fogDensity;
        cb.sunDir        = ctx.lightDir;
        cb.scattering    = ctx.fogScattering;
        cb.sunColor      = sunColor;
        cb.anisotropy    = ctx.fogAnisotropy;
        cb.fogColor      = ctx.fogColor;
        cb.heightFalloff = ctx.fogHeightFalloff;
        cb.baseHeight    = ctx.fogBaseHeight;
        cb.maxDistance   = ctx.fogMaxDistance;
        cb.steps         = ctx.fogSteps;
        cb.lightCount    = lightCount;
        cb.texelSize     = { 1.0f / static_cast<float>(texelW), 1.0f / static_cast<float>(texelH) };
        cb.shadowEnabled  = ctx.shadowEnabled ? 1 : 0;
        cb.sunShadowIndex = ctx.sunShadowIndex;
        Dx11Helpers::UpdateConstantBuffer(context, m_constantBuffer.Get(), cb);

        ID3D11ShaderResourceView* srvs[5] = {
            ctx.depth.GetSrv(),
            ctx.shadowMap.GetSrv(),
            m_lightBufferSrv.Get(),
            fogSrv,
            sceneSrv
        };
        context->PSSetShaderResources(0, 5, srvs);
        context->PSSetShader(ps, nullptr, 0);
        Dx11Helpers::DrawFullscreenTriangle(context);
        ctx.ClearBindings();
    };

    // 1. 1/2 解像度レイマーチング (-> fogHalfA)
    runSubPass(
        m_psRayMarch.GetPixelShader(),
        ctx.fogHalfA.GetRtv(), halfW, halfH,
        nullptr, nullptr,
        halfW, halfH
    );

    // 2. バイラテラル水平ブラー (fogHalfA -> fogHalfB)
    runSubPass(
        m_psBlurH.GetPixelShader(),
        ctx.fogHalfB.GetRtv(), halfW, halfH,
        ctx.fogHalfA.GetSrv(), nullptr,
        halfW, halfH
    );

    // 3. バイラテラル垂直ブラー (fogHalfB -> fogHalfA)
    runSubPass(
        m_psBlurV.GetPixelShader(),
        ctx.fogHalfA.GetRtv(), halfW, halfH,
        ctx.fogHalfB.GetSrv(), nullptr,
        halfW, halfH
    );

    // 4. HDR Ping-Pong 合成
    ctx.SwapHDR();
    runSubPass(
        m_psComposite.GetPixelShader(),
        ctx.GetCurrentHDR().GetRtv(), ctx.width, ctx.height,
        ctx.fogHalfA.GetSrv(), ctx.GetPreviousHDR().GetSrv(),
        ctx.width, ctx.height
    );
}
