#include "LightingPass.h"
#include "../Graphics/RenderContext.h"
#include "../Graphics/Dx11Helpers.h"
#include <algorithm>
#include <cstring>

using namespace DirectX;

bool LightingPass::Initialize(ID3D11Device* device, ID3D11DeviceContext* context) {
    if (!m_vs.InitVertexShader(device, "shaders/Lighting.hlsl", "VSMain") ||
        !m_ps.InitPixelShader(device, "shaders/Lighting.hlsl", "PSMain") ||
        !m_csBuildClusters.InitComputeShader(device, "shaders/ClusterCull.hlsl", "CSBuildClusters") ||
        !m_csCullLights.InitComputeShader(device, "shaders/ClusterCull.hlsl", "CSCullLights")) {
        return false;
    }

    if (!m_ibl.Initialize(device, context)) {
        return false;
    }

    if (!Dx11Helpers::CreateDynamicConstantBuffer<LightingCB>(device, m_constantBuffer) ||
        !Dx11Helpers::CreateDynamicConstantBuffer<ClusterCB>(device, m_clusterCB)) {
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

    auto createRwStructuredBuffer = [&](
        UINT stride,
        UINT count,
        Microsoft::WRL::ComPtr<ID3D11Buffer>& outBuf,
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>* outSrv,
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView>& outUav
    ) -> bool {
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth           = stride * count;
        desc.Usage               = D3D11_USAGE_DEFAULT;
        desc.BindFlags           = D3D11_BIND_UNORDERED_ACCESS | (outSrv ? D3D11_BIND_SHADER_RESOURCE : 0u);
        desc.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        desc.StructureByteStride = stride;
        if (FAILED(device->CreateBuffer(&desc, nullptr, &outBuf))) {
            return false;
        }
        if (outSrv) {
            D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
            srvDesc.Format              = DXGI_FORMAT_UNKNOWN;
            srvDesc.ViewDimension       = D3D11_SRV_DIMENSION_BUFFER;
            srvDesc.Buffer.FirstElement = 0;
            srvDesc.Buffer.NumElements  = count;
            if (FAILED(device->CreateShaderResourceView(outBuf.Get(), &srvDesc, outSrv->GetAddressOf()))) {
                return false;
            }
        }
        D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
        uavDesc.Format              = DXGI_FORMAT_UNKNOWN;
        uavDesc.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
        uavDesc.Buffer.FirstElement = 0;
        uavDesc.Buffer.NumElements  = count;
        return SUCCEEDED(device->CreateUnorderedAccessView(outBuf.Get(), &uavDesc, &outUav));
    };

    if (!createRwStructuredBuffer(sizeof(XMFLOAT4) * 2, kTotalClusters, m_clusterAabbBuf, nullptr, m_clusterAabbUav) ||
        !createRwStructuredBuffer(sizeof(UINT) * 2, kTotalClusters, m_clusterGridBuf, &m_clusterGridSrv, m_clusterGridUav) ||
        !createRwStructuredBuffer(sizeof(UINT), kMaxClusterLightIndices, m_clusterIndicesBuf, &m_clusterIndicesSrv, m_clusterIndicesUav) ||
        !createRwStructuredBuffer(sizeof(UINT), 1, m_clusterCounterBuf, nullptr, m_clusterCounterUav)) {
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
    m_csBuildClusters.Update(device);
    m_csCullLights.Update(device);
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

    if (ctx.clusteredShadingEnabled && m_csBuildClusters.GetComputeShader() && m_csCullLights.GetComputeShader()) {
        const UINT zero = 0u;
        context->UpdateSubresource(m_clusterCounterBuf.Get(), 0, nullptr, &zero, 0, 0);

        ClusterCB ccb{};
        ccb.view       = ctx.view;
        XMStoreFloat4x4(&ccb.invProj, XMMatrixInverse(nullptr, XMLoadFloat4x4(&ctx.proj)));
        ccb.nearZ      = ctx.nearZ;
        ccb.farZ       = ctx.farZ;
        ccb.lightCount = lightCount;
        Dx11Helpers::UpdateConstantBuffer(context, m_clusterCB.Get(), ccb);

        ID3D11Buffer* csCb = m_clusterCB.Get();
        context->CSSetConstantBuffers(0, 1, &csCb);

        ID3D11UnorderedAccessView* uavs[4] = {
            m_clusterAabbUav.Get(),
            m_clusterGridUav.Get(),
            m_clusterIndicesUav.Get(),
            m_clusterCounterUav.Get(),
        };
        context->CSSetUnorderedAccessViews(0, 4, uavs, nullptr);

        context->CSSetShader(m_csBuildClusters.GetComputeShader(), nullptr, 0);
        context->Dispatch(1, 1, kClusterZ);

        ID3D11ShaderResourceView* csSrv = m_lightBufferSrv.Get();
        context->CSSetShaderResources(0, 1, &csSrv);
        context->CSSetShader(m_csCullLights.GetComputeShader(), nullptr, 0);
        context->Dispatch((kTotalClusters + 63u) / 64u, 1, 1);

        ID3D11UnorderedAccessView* nullUavs[4]{};
        ID3D11ShaderResourceView*  nullSrv = nullptr;
        context->CSSetUnorderedAccessViews(0, 4, nullUavs, nullptr);
        context->CSSetShaderResources(0, 1, &nullSrv);
        context->CSSetShader(nullptr, nullptr, 0);
    }

    ctx.iblIrradianceSrv = m_ibl.GetIrradianceSrv();
    ctx.iblPrefilterSrv  = m_ibl.GetPrefilterSrv();
    ctx.iblBrdfLutSrv    = m_ibl.GetBrdfLutSrv();
    ctx.lightBufferSrv   = m_lightBufferSrv.Get();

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

    cb.view             = ctx.view;
    cb.time             = ctx.time;
    cb.iblRotation      = ctx.iblRotation;
    cb.nearZ            = ctx.nearZ;
    cb.farZ             = ctx.farZ;
    cb.clusteredEnabled = ctx.clusteredShadingEnabled ? 1 : 0;
    cb.clusterHeatmap   = ctx.clusterHeatmap ? 1 : 0;
    cb.sunShadowIndex   = ctx.sunShadowIndex;
    cb.csmVisualize     = ctx.csmVisualize ? 1 : 0;
    cb.csmSplits        = { ctx.csmSplits[1], ctx.csmSplits[2], ctx.csmSplits[3], static_cast<float>(ctx.sunCascadeCount) };
    for (size_t i = 0; i < RenderContext::kMaxLightingLayers; ++i) {
        const auto& lc = ctx.lightingLayers[i];
        cb.layerScale[i] = { lc.directScale, lc.iblScale, lc.shadowStrength, lc.pitchScale };
        cb.layerTint[i]  = { lc.tintColor.x, lc.tintColor.y, lc.tintColor.z, 1.0f };
    }
    Dx11Helpers::UpdateConstantBuffer(context, m_constantBuffer.Get(), cb);

    ID3D11Buffer* psCB = m_constantBuffer.Get();
    context->PSSetConstantBuffers(0, 1, &psCB);

    ID3D11ShaderResourceView* srvs[19] = {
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
        m_clusterGridSrv.Get(),
        m_clusterIndicesSrv.Get(),
    };
    context->PSSetShaderResources(0, 19, srvs);

    ID3D11SamplerState* samplers[2] = { m_shadowSampler.Get(), m_linearClampSampler.Get() };
    context->PSSetSamplers(0, 2, samplers);

    context->VSSetShader(m_vs.GetVertexShader(), nullptr, 0);
    context->PSSetShader(m_ps.GetPixelShader(), nullptr, 0);
    Dx11Helpers::DrawFullscreenTriangle(context);

    ctx.ClearBindings();
}
