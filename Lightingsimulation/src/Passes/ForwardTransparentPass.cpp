#include "ForwardTransparentPass.h"
#include "../Graphics/Dx11Helpers.h"
#include "../Graphics/IBLResources.h"
#include "../Graphics/Material.h"
#include "../Graphics/Mesh.h"
#include "../Graphics/RenderContext.h"
#include "../Scene/Scene.h"
#include <algorithm>
#include <cstdint>
#include <vector>

using namespace DirectX;

bool ForwardTransparentPass::Initialize(ID3D11Device* device) {
    if (!m_vs.InitVertexShader(device, "shaders/ForwardTransparent.hlsl", "VSMain") ||
        !m_ps.InitPixelShader(device, "shaders/ForwardTransparent.hlsl", "PSMain")) {
        return false;
    }

    constexpr D3D11_INPUT_ELEMENT_DESC layoutDesc[] = {
        { "POSITION",     0, DXGI_FORMAT_R32G32B32_FLOAT,    0, offsetof(Vertex, position),    D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL",       0, DXGI_FORMAT_R32G32B32_FLOAT,    0, offsetof(Vertex, normal),      D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD",     0, DXGI_FORMAT_R32G32_FLOAT,       0, offsetof(Vertex, uv),          D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TANGENT",      0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(Vertex, tangent),     D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_UINT,  0, offsetof(Vertex, boneIndices), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "BLENDWEIGHT",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(Vertex, boneWeights), D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    ID3DBlob* vsBlob = m_vs.GetBytecode();
    if (FAILED(device->CreateInputLayout(layoutDesc, _countof(layoutDesc), vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &m_inputLayout))) {
        return false;
    }

    if (!Dx11Helpers::CreateDynamicConstantBuffer<PerFrameCB>(device, m_perFrameCB) ||
        !Dx11Helpers::CreateDynamicConstantBuffer<PerObjectCB>(device, m_perObjectCB) ||
        !Dx11Helpers::CreateDynamicConstantBuffer<BoneCB>(device, m_boneCB)) {
        return false;
    }

    auto createSolidTex = [&](uint32_t rgba, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& outSrv) -> bool {
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = 1;
        td.Height           = 1;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage            = D3D11_USAGE_IMMUTABLE;
        td.BindFlags        = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{ &rgba, sizeof(rgba), 0 };
        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
        if (FAILED(device->CreateTexture2D(&td, &init, &tex))) {
            return false;
        }
        return SUCCEEDED(device->CreateShaderResourceView(tex.Get(), nullptr, &outSrv));
    };

    if (!createSolidTex(0xFFFFFFFFu, m_whiteSrv) ||
        !createSolidTex(0xFFFF8080u, m_flatNormalSrv)) {
        return false;
    }

    D3D11_SAMPLER_DESC wrapDesc{};
    wrapDesc.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    wrapDesc.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
    wrapDesc.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
    wrapDesc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    wrapDesc.MaxLOD   = D3D11_FLOAT32_MAX;
    if (FAILED(device->CreateSamplerState(&wrapDesc, &m_linearWrapSampler))) {
        return false;
    }

    D3D11_SAMPLER_DESC clampDesc = wrapDesc;
    clampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    clampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    clampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    if (FAILED(device->CreateSamplerState(&clampDesc, &m_linearClampSampler))) {
        return false;
    }

    D3D11_RASTERIZER_DESC rsDesc{};
    rsDesc.FillMode = D3D11_FILL_SOLID;
    rsDesc.CullMode = D3D11_CULL_BACK;
    rsDesc.DepthClipEnable = TRUE;
    if (FAILED(device->CreateRasterizerState(&rsDesc, &m_rasterizerState))) {
        return false;
    }

    // 深度テスト有効・深度書き込み無効 (G-Buffer の深度で隠面消去)
    D3D11_DEPTH_STENCIL_DESC dsDesc{};
    dsDesc.DepthEnable    = TRUE;
    dsDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dsDesc.DepthFunc      = D3D11_COMPARISON_LESS_EQUAL;
    if (FAILED(device->CreateDepthStencilState(&dsDesc, &m_depthStencilState))) {
        return false;
    }

    D3D11_BLEND_DESC blendDesc{};
    blendDesc.RenderTarget[0].BlendEnable           = TRUE;
    blendDesc.RenderTarget[0].SrcBlend              = D3D11_BLEND_SRC_ALPHA;
    blendDesc.RenderTarget[0].DestBlend             = D3D11_BLEND_INV_SRC_ALPHA;
    blendDesc.RenderTarget[0].BlendOp               = D3D11_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].SrcBlendAlpha         = D3D11_BLEND_ONE;
    blendDesc.RenderTarget[0].DestBlendAlpha        = D3D11_BLEND_INV_SRC_ALPHA;
    blendDesc.RenderTarget[0].BlendOpAlpha          = D3D11_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    return SUCCEEDED(device->CreateBlendState(&blendDesc, &m_blendState));
}

void ForwardTransparentPass::UpdateShaders(ID3D11Device* device) {
    m_vs.Update(device);
    m_ps.Update(device);
}

void ForwardTransparentPass::Execute(RenderContext& ctx) {
    if (!enabled || !ctx.context || !ctx.scene) {
        return;
    }

    struct TransparentDrawItem {
        float                         distSq = 0.0f;
        const Mesh*                   mesh   = nullptr;
        const SubMesh*                sub    = nullptr;
        const Material*               mat    = nullptr;
        const MeshRendererComponent*  mr     = nullptr;
        const XMFLOAT4X4*             world  = nullptr;
        const XMFLOAT4X4*             worldInvT = nullptr;
        const AnimatorComponent*      anim   = nullptr;
    };

    std::vector<TransparentDrawItem> items;
    const XMVECTOR camPosV = XMLoadFloat3(&ctx.cameraPos);

    for (EntityId id : ctx.scene->GetEntities()) {
        if (!ctx.scene->IsActiveInHierarchy(id)) {
            continue;
        }
        const auto* mr = ctx.scene->GetMeshRenderer(id);
        const auto* tr = ctx.scene->GetTransform(id);
        if (!mr || !tr || !mr->mesh || !mr->mesh->IsValid() || mr->materials.empty()) {
            continue;
        }

        const XMFLOAT4X4* worldPtr     = &tr->worldMatrix;
        const XMFLOAT4X4* worldInvTPtr = &tr->worldInvTranspose;
        const AnimatorComponent* anim  = nullptr;
        if (mr->mesh->IsSkinned() && mr->animatorEntity != kInvalidEntity) {
            anim = ctx.scene->GetAnimator(mr->animatorEntity);
            if (const auto* animTr = ctx.scene->GetTransform(mr->animatorEntity)) {
                worldPtr     = &animTr->worldMatrix;
                worldInvTPtr = &animTr->worldInvTranspose;
            }
        }

        const XMVECTOR objPos = XMVectorSet(worldPtr->_41, worldPtr->_42, worldPtr->_43, 1.0f);
        const float distSq = XMVectorGetX(XMVector3LengthSq(XMVectorSubtract(objPos, camPosV)));

        auto resolveSlotMat = [&](UINT idx) -> const Material* {
            if (idx < mr->materials.size() && mr->materials[idx]) {
                return mr->materials[idx].get();
            }
            return mr->materials[0].get();
        };

        const auto& subMeshes = mr->mesh->GetSubMeshes();
        if (!subMeshes.empty()) {
            for (const SubMesh& sub : subMeshes) {
                const Material* mat = resolveSlotMat(sub.materialIndex);
                if (mat && mat->transparent) {
                    items.push_back({ distSq, mr->mesh, &sub, mat, mr, worldPtr, worldInvTPtr, anim });
                }
            }
        } else {
            const Material* mat = resolveSlotMat(0);
            if (mat && mat->transparent) {
                items.push_back({ distSq, mr->mesh, nullptr, mat, mr, worldPtr, worldInvTPtr, anim });
            }
        }
    }

    if (items.empty()) {
        return;
    }

    // Back-to-Front (カメラから遠い順にソート)
    std::sort(items.begin(), items.end(), [](const TransparentDrawItem& a, const TransparentDrawItem& b) {
        return a.distSq > b.distSq;
    });

    ID3D11DeviceContext*    context = ctx.context;
    ID3D11RenderTargetView* rtv     = ctx.GetCurrentHDR().GetRtv();
    ID3D11DepthStencilView* dsv     = ctx.depth.GetDsv();
    context->OMSetRenderTargets(1, &rtv, dsv);

    D3D11_VIEWPORT vp{};
    vp.Width    = static_cast<float>(ctx.width);
    vp.Height   = static_cast<float>(ctx.height);
    vp.MaxDepth = 1.0f;
    context->RSSetViewports(1, &vp);
    context->RSSetState(m_rasterizerState.Get());
    context->OMSetDepthStencilState(m_depthStencilState.Get(), 0);
    constexpr float blendFactor[4] = { 0, 0, 0, 0 };
    context->OMSetBlendState(m_blendState.Get(), blendFactor, 0xFFFFFFFFu);

    context->IASetInputLayout(m_inputLayout.Get());
    context->VSSetShader(m_vs.GetVertexShader(), nullptr, 0);
    context->PSSetShader(m_ps.GetPixelShader(), nullptr, 0);

    PerFrameCB fcb{};
    fcb.viewProj        = ctx.viewProj;
    fcb.cameraPos       = ctx.cameraPos;
    fcb.lightCount      = static_cast<UINT>((std::min)(ctx.lights.size(), static_cast<size_t>(64)));
    fcb.iblIntensity    = ctx.iblIntensity;
    fcb.iblRotation     = ctx.iblRotation;
    fcb.maxPrefilterLod = IBLResources::kMaxPrefilterLod;
    Dx11Helpers::UpdateConstantBuffer(context, m_perFrameCB.Get(), fcb);

    ID3D11Buffer* vsCBs[3] = { m_perFrameCB.Get(), m_perObjectCB.Get(), m_boneCB.Get() };
    ID3D11Buffer* psCBs[2] = { m_perFrameCB.Get(), m_perObjectCB.Get() };
    context->VSSetConstantBuffers(0, 3, vsCBs);
    context->PSSetConstantBuffers(0, 2, psCBs);

    ID3D11SamplerState* samplers[2] = { m_linearWrapSampler.Get(), m_linearClampSampler.Get() };
    context->PSSetSamplers(0, 2, samplers);

    ID3D11ShaderResourceView* sharedSrvs[4] = {
        ctx.lightBufferSrv,
        ctx.iblIrradianceSrv,
        ctx.iblPrefilterSrv,
        ctx.iblBrdfLutSrv,
    };
    context->PSSetShaderResources(3, 4, sharedSrvs);

    BoneCB boneCb{};
    Dx11Helpers::UpdateConstantBuffer(context, m_boneCB.Get(), boneCb);
    bool lastWasSkinned = false;

    for (const TransparentDrawItem& item : items) {
        if (item.anim && !item.anim->boneMatrices.empty()) {
            boneCb.hasSkinning = 1u;
            const size_t cnt = (std::min)(item.anim->boneMatrices.size(), static_cast<size_t>(256));
            for (size_t bi = 0; bi < cnt; ++bi) {
                boneCb.boneMatrices[bi] = item.anim->boneMatrices[bi];
            }
            Dx11Helpers::UpdateConstantBuffer(context, m_boneCB.Get(), boneCb);
            lastWasSkinned = true;
        } else if (lastWasSkinned) {
            boneCb.hasSkinning = 0u;
            Dx11Helpers::UpdateConstantBuffer(context, m_boneCB.Get(), boneCb);
            lastWasSkinned = false;
        }

        const Material* m  = item.mat;
        const auto*     mr = item.mr;
        PerObjectCB ocb{};
        ocb.world             = *item.world;
        ocb.worldInvTranspose = *item.worldInvT;
        ocb.albedoMetallic    = { m->baseColor.x * mr->albedo.x, m->baseColor.y * mr->albedo.y, m->baseColor.z * mr->albedo.z, m->metallic * mr->metallic };
        ocb.uvTransform       = { m->uvScale.x, m->uvScale.y, m->uvOffset.x, m->uvOffset.y };
        ocb.roughness         = m->roughness * mr->roughness;
        ocb.opacity           = m->opacity;
        ocb.useTextures       = mr->useTextures ? 1u : 0u;
        Dx11Helpers::UpdateConstantBuffer(context, m_perObjectCB.Get(), ocb);

        ID3D11ShaderResourceView* texSrvs[3] = {
            (mr->useTextures && m->albedoSrv)            ? m->albedoSrv.Get()            : m_whiteSrv.Get(),
            (mr->useTextures && m->normalSrv)            ? m->normalSrv.Get()            : m_flatNormalSrv.Get(),
            (mr->useTextures && m->metallicRoughnessSrv) ? m->metallicRoughnessSrv.Get() : m_whiteSrv.Get(),
        };
        context->PSSetShaderResources(0, 3, texSrvs);

        if (item.sub) {
            item.mesh->BindBuffers(context);
            item.mesh->DrawSubMesh(context, *item.sub);
        } else {
            item.mesh->Draw(context);
        }
    }

    context->OMSetBlendState(nullptr, blendFactor, 0xFFFFFFFFu);
    ctx.ClearBindings();
}
