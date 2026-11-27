#include "LightingPass.h"
#include "../Graphics/RenderContext.h"
#include "../Graphics/Dx11Helpers.h"
#include <algorithm>
#include <cstring>

using namespace DirectX;

bool LightingPass::Initialize(ID3D11Device* device, ID3D11DeviceContext* context) {
    if (!m_vs.InitVertexShader(device, "shaders/Lighting.hlsl", "VSMain") ||
        !m_ps.InitPixelShader(device, "shaders/Lighting.hlsl", "PSMain")) {
        return false;
    }

    if (!m_ibl.Initialize(device, context)) {
        return false;
    }

    if (!Dx11Helpers::CreateDynamicConstantBuffer<LightingCB>(device, m_constantBuffer)) {
        return false;
    }

    auto createStructuredBuffer = [&](
        UINT stride,
        UINT maxCount,
        Microsoft::WRL::ComPtr<ID3D11Buffer>& outBuf,
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& outSrv
    ) -> bool {
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth           = stride * maxCount;
        desc.Usage               = D3D11_USAGE_DYNAMIC;
        desc.BindFlags           = D3D11_BIND_SHADER_RESOURCE;
        desc.CPUAccessFlags      = D3D11_CPU_ACCESS_WRITE;
        desc.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        desc.StructureByteStride = stride;
        if (FAILED(device->CreateBuffer(&desc, nullptr, &outBuf))) {
            return false;
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format              = DXGI_FORMAT_UNKNOWN;
        srvDesc.ViewDimension       = D3D11_SRV_DIMENSION_BUFFER;
        srvDesc.Buffer.FirstElement = 0;
        srvDesc.Buffer.NumElements  = maxCount;
        return SUCCEEDED(device->CreateShaderResourceView(outBuf.Get(), &srvDesc, &outSrv));
    };

    if (!createStructuredBuffer(sizeof(LightData), kMaxLights, m_lightBuffer, m_lightBufferSrv) ||
        !createStructuredBuffer(sizeof(MaterialInstanceData), kMaxMaterialInstances, m_materialBuffer, m_materialBufferSrv)) {
        return false;
    }

    D3D11_TEXTURE2D_DESC rampDesc{};
    rampDesc.Width            = 256;
    rampDesc.Height           = 1;
    rampDesc.MipLevels        = 1;
    rampDesc.ArraySize        = 1;
    rampDesc.Format           = DXGI_FORMAT_R32G32_FLOAT;
    rampDesc.SampleDesc.Count = 1;
    rampDesc.Usage            = D3D11_USAGE_DYNAMIC;
    rampDesc.BindFlags        = D3D11_BIND_SHADER_RESOURCE;
    rampDesc.CPUAccessFlags   = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateTexture2D(&rampDesc, nullptr, &m_toonRampTex)) ||
        FAILED(device->CreateShaderResourceView(m_toonRampTex.Get(), nullptr, &m_toonRampSrv))) {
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
    sampDesc.Filter         = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    sampDesc.AddressU       = D3D11_TEXTURE_ADDRESS_BORDER;
    sampDesc.AddressV       = D3D11_TEXTURE_ADDRESS_BORDER;
    sampDesc.AddressW       = D3D11_TEXTURE_ADDRESS_BORDER;
    sampDesc.BorderColor[0] = 1.0f;
    sampDesc.BorderColor[1] = 1.0f;
    sampDesc.BorderColor[2] = 1.0f;
    sampDesc.BorderColor[3] = 1.0f;
    sampDesc.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    if (FAILED(device->CreateSamplerState(&sampDesc, &m_shadowSampler))) {
        return false;
    }

    D3D11_SAMPLER_DESC linDesc{};
    linDesc.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    linDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    linDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    linDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    linDesc.MaxLOD   = D3D11_FLOAT32_MAX;
    if (FAILED(device->CreateSamplerState(&linDesc, &m_linearClampSampler))) {
        return false;
    }

    return true;
}

void LightingPass::UpdateShaders(ID3D11Device* device) {
    m_vs.Update(device);
    m_ps.Update(device);
}

void LightingPass::Execute(RenderContext& ctx) {
    if (!enabled || !ctx.context) {
        return;
    }

    ID3D11DeviceContext* context = ctx.context;

    const UINT lightCount = static_cast<UINT>(std::min<size_t>(ctx.lights.size(), kMaxLights));
    if (lightCount > 0) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context->Map(m_lightBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            std::memcpy(mapped.pData, ctx.lights.data(), sizeof(LightData) * lightCount);
            context->Unmap(m_lightBuffer.Get(), 0);
        }
    }

    const UINT matCount = static_cast<UINT>(std::min<size_t>(ctx.materialInstances.size(), kMaxMaterialInstances));
    if (matCount > 0) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context->Map(m_materialBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            std::memcpy(mapped.pData, ctx.materialInstances.data(), sizeof(MaterialInstanceData) * matCount);
            context->Unmap(m_materialBuffer.Get(), 0);
        }
    }

    ctx.hdrAIsCurrent = true;
    ID3D11RenderTargetView* rtv = ctx.GetCurrentHDR().GetRtv();
    context->OMSetRenderTargets(1, &rtv, nullptr);

    D3D11_VIEWPORT vp{};
    vp.Width    = static_cast<float>(ctx.width);
    vp.Height   = static_cast<float>(ctx.height);
    vp.MaxDepth = 1.0f;
    context->RSSetViewports(1, &vp);
    context->RSSetState(m_rasterizerState.Get());
    context->OMSetDepthStencilState(m_depthStencilState.Get(), 0);

    LightingCB cb{};
    cb.invViewProj      = ctx.invViewProj;
    for (size_t i = 0; i < RenderContext::kMaxShadowMaps; ++i) {
        cb.shadowViewProjs[i] = ctx.shadowViewProjs[i];
    }
    cb.cameraPos        = ctx.cameraPos;
    cb.lightCount       = lightCount;
    cb.shadowBias       = ctx.shadowBias;
    cb.shadowNormalBias = ctx.shadowNormalBias;
    cb.shadowEnabled    = ctx.shadowEnabled ? 1 : 0;
    cb.shadowPcf        = ctx.shadowPcf ? 1 : 0;
    cb.shadowMapSize    = static_cast<float>(ctx.shadowMapSize);
    cb.ssaoEnabled      = ctx.ssaoEnabled ? 1 : 0;
    cb.iblIntensity         = ctx.iblIntensity;
    cb.drawSkybox           = ctx.drawSkybox ? 1 : 0;
    cb.maxPrefilterLod      = IBLResources::kMaxPrefilterLod;
    cb.toonBlend            = ctx.toonBlend;
    cb.toonThreshold        = ctx.toonThreshold;
    cb.toonSoftness         = ctx.toonSoftness;
    cb.toonShadowFloor          = ctx.toonShadowFloor;
    cb.toonIndirectSat          = ctx.toonIndirectSat;
    cb.toonIndirectCurveEnabled = ctx.toonIndirectCurveEnabled ? 1 : 0;
    cb.toonShadowTint           = ctx.toonShadowTint;

    if (ctx.toonCurveDirty && m_toonRampTex) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context->Map(m_toonRampTex.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            auto* dst = reinterpret_cast<XMFLOAT2*>(mapped.pData);
            for (UINT i = 0; i < 256; ++i) {
                const float t = static_cast<float>(i) / 255.0f;
                dst[i].x = ctx.toonDirectCurve.Evaluate(t);
                dst[i].y = ctx.toonIndirectCurve.Evaluate(t);
            }
            context->Unmap(m_toonRampTex.Get(), 0);
            ctx.toonCurveDirty = false;
        }
    }

    cb.view        = ctx.view;
    cb.time        = ctx.time;
    cb.iblRotation = ctx.iblRotation;
    for (size_t i = 0; i < RenderContext::kMaxLightingLayers; ++i) {
        const auto& lc = ctx.lightingLayers[i];
        cb.layerScale[i] = { lc.directScale, lc.iblScale, lc.shadowStrength, lc.pitchScale };
        cb.layerTint[i]  = { lc.tintColor.x, lc.tintColor.y, lc.tintColor.z, 1.0f };
    }
    Dx11Helpers::UpdateConstantBuffer(context, m_constantBuffer.Get(), cb);

    ID3D11Buffer* psCB = m_constantBuffer.Get();
    context->PSSetConstantBuffers(0, 1, &psCB);

    ID3D11ShaderResourceView* srvs[17] = {
        ctx.rt0AlbedoMetallic.GetSrv(),
        ctx.rt1NormalRoughness.GetSrv(),
        ctx.rt2Ids.GetSrv(),
        ctx.depth.GetSrv(),
        ctx.shadowMap.GetSrv(),
        ctx.ssaoBlurred.GetSrv(),
        m_lightBufferSrv.Get(),
        m_ibl.GetIrradianceSrv(),
        m_ibl.GetPrefilterSrv(),
        m_ibl.GetBrdfLutSrv(),
        m_ibl.GetEnvMapSrv(),
        m_materialBufferSrv.Get(),
        (ctx.cookieSrvs.size() > 0) ? ctx.cookieSrvs[0] : nullptr,
        (ctx.cookieSrvs.size() > 1) ? ctx.cookieSrvs[1] : nullptr,
        (ctx.cookieSrvs.size() > 2) ? ctx.cookieSrvs[2] : nullptr,
        (ctx.cookieSrvs.size() > 3) ? ctx.cookieSrvs[3] : nullptr,
        m_toonRampSrv.Get(),
    };
    context->PSSetShaderResources(0, 17, srvs);

    ID3D11SamplerState* samplers[2] = { m_shadowSampler.Get(), m_linearClampSampler.Get() };
    context->PSSetSamplers(0, 2, samplers);

    context->VSSetShader(m_vs.GetVertexShader(), nullptr, 0);
    context->PSSetShader(m_ps.GetPixelShader(), nullptr, 0);
    Dx11Helpers::DrawFullscreenTriangle(context);

    ctx.ClearBindings();
}
