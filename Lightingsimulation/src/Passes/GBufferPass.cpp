#include "GBufferPass.h"
#include "../Graphics/Dx11Helpers.h"
#include "../Graphics/Frustum.h"
#include "../Graphics/Material.h"
#include "../Graphics/Mesh.h"
#include "../Graphics/RenderContext.h"
#include "../Scene/Scene.h"
#include <unordered_map>

using namespace DirectX;
using Microsoft::WRL::ComPtr;

namespace {

ComPtr<ID3D11ShaderResourceView> Create1x1Texture(ID3D11Device* device, const unsigned char rgba[4]) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width            = 1;
    desc.Height           = 1;
    desc.MipLevels        = 1;
    desc.ArraySize        = 1;
    desc.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage            = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags        = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA data{};
    data.pSysMem     = rgba;
    data.SysMemPitch = 4;

    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(device->CreateTexture2D(&desc, &data, &tex))) {
        return nullptr;
    }

    ComPtr<ID3D11ShaderResourceView> srv;
    device->CreateShaderResourceView(tex.Get(), nullptr, &srv);
    return srv;
}

} // namespace

bool GBufferPass::Initialize(ID3D11Device* device) {
    if (!m_vs.InitVertexShader(device, "shaders/GBuffer.hlsl", "VSMain") ||
        !m_ps.InitPixelShader(device, "shaders/GBuffer.hlsl", "PSMain")) {
        return false;
    }

    constexpr D3D11_INPUT_ELEMENT_DESC inputLayoutDesc[] = {
        { "POSITION",     0, DXGI_FORMAT_R32G32B32_FLOAT,    0, offsetof(Vertex, position),    D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL",       0, DXGI_FORMAT_R32G32B32_FLOAT,    0, offsetof(Vertex, normal),      D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD",     0, DXGI_FORMAT_R32G32_FLOAT,       0, offsetof(Vertex, uv),          D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TANGENT",      0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(Vertex, tangent),     D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_UINT,  0, offsetof(Vertex, boneIndices), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "BLENDWEIGHT",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(Vertex, boneWeights), D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };

    ID3DBlob* vsBytecode = m_vs.GetBytecode();
    if (FAILED(device->CreateInputLayout(
        inputLayoutDesc,
        _countof(inputLayoutDesc),
        vsBytecode->GetBufferPointer(),
        vsBytecode->GetBufferSize(),
        &m_inputLayout
    ))) {
        return false;
    }

    if (!Dx11Helpers::CreateDynamicConstantBuffer<PerFrameCB>(device, m_perFrameCB) ||
        !Dx11Helpers::CreateDynamicConstantBuffer<PerObjectCB>(device, m_perObjectCB) ||
        !Dx11Helpers::CreateDynamicConstantBuffer<BoneCB>(device, m_boneCB)) {
        return false;
    }

    D3D11_RASTERIZER_DESC rsDesc{};
    rsDesc.FillMode        = D3D11_FILL_SOLID;
    rsDesc.CullMode        = D3D11_CULL_BACK;
    rsDesc.DepthClipEnable = TRUE;
    if (FAILED(device->CreateRasterizerState(&rsDesc, &m_rasterizerState))) {
        return false;
    }

    D3D11_DEPTH_STENCIL_DESC dsDesc{};
    dsDesc.DepthEnable    = TRUE;
    dsDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dsDesc.DepthFunc      = D3D11_COMPARISON_LESS;
    if (FAILED(device->CreateDepthStencilState(&dsDesc, &m_depthStencilState))) {
        return false;
    }

    D3D11_SAMPLER_DESC sampDesc{};
    sampDesc.Filter         = D3D11_FILTER_ANISOTROPIC;
    sampDesc.MaxAnisotropy  = 8;
    sampDesc.AddressU       = D3D11_TEXTURE_ADDRESS_WRAP;
    sampDesc.AddressV       = D3D11_TEXTURE_ADDRESS_WRAP;
    sampDesc.AddressW       = D3D11_TEXTURE_ADDRESS_WRAP;
    sampDesc.MaxLOD         = D3D11_FLOAT32_MAX;
    if (FAILED(device->CreateSamplerState(&sampDesc, &m_linearWrapSampler))) {
        return false;
    }

    return CreateDefaultTextures(device);
}

bool GBufferPass::CreateDefaultTextures(ID3D11Device* device) {
    constexpr unsigned char kWhite[4]      = { 255, 255, 255, 255 };
    constexpr unsigned char kFlatNormal[4] = { 128, 128, 255, 255 };
    m_whiteSrv      = Create1x1Texture(device, kWhite);
    m_flatNormalSrv = Create1x1Texture(device, kFlatNormal);
    return m_whiteSrv && m_flatNormalSrv;
}

void GBufferPass::UpdateShaders(ID3D11Device* device) {
    m_vs.Update(device);
    m_ps.Update(device);
}

void GBufferPass::SetPerObjectConstants(
    ID3D11DeviceContext* context,
    const XMFLOAT4X4& world,
    const XMFLOAT4X4& worldInvTranspose,
    const XMFLOAT3& albedo,
    float metallic,
    float roughness,
    UINT materialId,
    UINT lightingId,
    UINT outlineMask,
    bool useChecker,
    UINT useTextures,
    float hologramDither,
    UINT materialIndex,
    UINT entityId,
    const XMFLOAT2& uvScale,
    const XMFLOAT2& uvOffset
) {
    PerObjectCB obj{};
    obj.world             = world;
    obj.worldInvTranspose = worldInvTranspose;
    obj.albedoMetallic    = { albedo.x, albedo.y, albedo.z, metallic };
    obj.uvTransform       = { uvScale.x, uvScale.y, uvOffset.x, uvOffset.y };
    obj.roughness         = roughness;
    obj.materialId        = materialId;
    obj.lightingId        = lightingId;
    obj.outlineMask       = outlineMask;
    obj.useChecker        = useChecker ? 1u : 0u;
    obj.useTextures       = useTextures;
    obj.hologramDither    = hologramDither;
    obj.materialIndex     = materialIndex;
    obj.entityId          = entityId;
    Dx11Helpers::UpdateConstantBuffer(context, m_perObjectCB.Get(), obj);
}

void GBufferPass::Execute(RenderContext& ctx) {
    if (!enabled || !ctx.context) {
        return;
    }

    ID3D11DeviceContext* context = ctx.context;

    ID3D11RenderTargetView* rtvs[4] = {
        ctx.rt0AlbedoMetallic.GetRtv(),
        ctx.rt1NormalRoughness.GetRtv(),
        ctx.rt2Ids.GetRtv(),
        ctx.rt3EntityId.GetRtv(),
    };
    ID3D11DepthStencilView* dsv = ctx.depth.GetDsv();

    constexpr float clearZero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    context->ClearRenderTargetView(rtvs[0], clearZero);
    context->ClearRenderTargetView(rtvs[1], clearZero);
    context->ClearRenderTargetView(rtvs[2], clearZero);
    context->ClearRenderTargetView(rtvs[3], clearZero);
    context->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

    context->OMSetRenderTargets(4, rtvs, dsv);

    D3D11_VIEWPORT vp{};
    vp.Width    = static_cast<float>(ctx.width);
    vp.Height   = static_cast<float>(ctx.height);
    vp.MaxDepth = 1.0f;
    context->RSSetViewports(1, &vp);
    context->RSSetState(m_rasterizerState.Get());
    context->OMSetDepthStencilState(m_depthStencilState.Get(), 0);

    context->IASetInputLayout(m_inputLayout.Get());
    context->VSSetShader(m_vs.GetVertexShader(), nullptr, 0);
    context->PSSetShader(m_ps.GetPixelShader(), nullptr, 0);

    PerFrameCB frame{};
    XMMATRIX vpMat = XMLoadFloat4x4(&ctx.viewProj);
    XMStoreFloat4x4(&frame.viewProj, vpMat);
    Dx11Helpers::UpdateConstantBuffer(context, m_perFrameCB.Get(), frame);

    ID3D11Buffer* vsCBs[3] = { m_perFrameCB.Get(), m_perObjectCB.Get(), m_boneCB.Get() };
    ID3D11Buffer* psCBs[1] = { m_perObjectCB.Get() };
    context->VSSetConstantBuffers(0, 3, vsCBs);
    context->PSSetConstantBuffers(1, 1, psCBs);

    BoneCB boneCb{};
    Dx11Helpers::UpdateConstantBuffer(context, m_boneCB.Get(), boneCb);
    bool lastWasSkinned = false;

    ID3D11SamplerState* samp = m_linearWrapSampler.Get();
    context->PSSetSamplers(0, 1, &samp);

    // フレームごとのマテリアルインスタンス GPU テーブルを構築 (index 0 = デフォルト)
    ctx.materialInstances.clear();
    ctx.materialInstances.push_back(MaterialInstanceData{});
    std::unordered_map<const Material*, UINT> matIndexCache;
    auto registerMaterial = [&](const Material* mat) -> UINT {
        if (!mat) {
            return 0u;
        }
        auto it = matIndexCache.find(mat);
        if (it != matIndexCache.end()) {
            return it->second;
        }
        if (ctx.materialInstances.size() >= 256) {
            return 0u;
        }
        const UINT idx = static_cast<UINT>(ctx.materialInstances.size());
        ctx.materialInstances.push_back(mat->ToGpuData());
        matIndexCache.emplace(mat, idx);
        return idx;
    };

    auto drawSingleRenderer = [&](
        const Mesh* mesh,
        const std::vector<std::shared_ptr<Material>>* slotMaterials,
        ID3D11ShaderResourceView* overrideAlbedoSrv,
        const XMFLOAT4X4& world,
        const XMFLOAT4X4& worldInvT,
        const XMFLOAT3& albedo,
        float metallic,
        float roughness,
        UINT materialId,
        UINT lightingId,
        UINT outlineMask,
        bool useChecker,
        bool useTextures,
        UINT entityId
    ) {
        if (!mesh || !mesh->IsValid()) {
            return;
        }
        const auto& subMeshes = mesh->GetSubMeshes();
        const auto& materials = mesh->GetMaterials();

        auto resolveSlotMaterial = [&](UINT matIndex) -> const Material* {
            if (!slotMaterials || slotMaterials->empty()) {
                return nullptr;
            }
            if (matIndex < slotMaterials->size() && (*slotMaterials)[matIndex]) {
                return (*slotMaterials)[matIndex].get();
            }
            return (*slotMaterials)[0].get();
        };

        if (!subMeshes.empty()) {
            mesh->BindBuffers(context);
            for (const SubMesh& sub : subMeshes) {
                const Material*      slotMat = resolveSlotMaterial(sub.materialIndex);
                if (slotMat && slotMat->transparent) {
                    continue;
                }
                const ModelMaterial* modelMat = (sub.materialIndex < materials.size()) ? &materials[sub.materialIndex] : nullptr;

                const UINT effectiveMatId = slotMat ? static_cast<UINT>(slotMat->shadingModel) : materialId;
                const XMFLOAT3 baseCol = slotMat ? slotMat->baseColor : (modelMat ? modelMat->baseColor : XMFLOAT3(1.0f, 1.0f, 1.0f));
                const float    baseMet = slotMat ? slotMat->metallic  : (modelMat ? modelMat->metallicFactor : 1.0f);
                const float    baseRgh = slotMat ? slotMat->roughness : (modelMat ? modelMat->roughnessFactor : 1.0f);

                const XMFLOAT3 finalAlbedo{
                    baseCol.x * albedo.x,
                    baseCol.y * albedo.y,
                    baseCol.z * albedo.z
                };
                const float finalMetallic  = baseMet * metallic;
                const float finalRoughness = baseRgh * roughness;

                if (useTextures) {
                    ID3D11ShaderResourceView* matAlb = slotMat ? slotMat->albedoSrv.Get() : (modelMat ? modelMat->albedoSrv.Get() : nullptr);
                    ID3D11ShaderResourceView* matNrm = slotMat ? slotMat->normalSrv.Get() : (modelMat ? modelMat->normalSrv.Get() : nullptr);
                    ID3D11ShaderResourceView* matMr  = slotMat ? slotMat->metallicRoughnessSrv.Get() : (modelMat ? modelMat->metallicRoughnessSrv.Get() : nullptr);

                    ID3D11ShaderResourceView* albSrv = overrideAlbedoSrv
                        ? overrideAlbedoSrv
                        : (matAlb ? matAlb : m_whiteSrv.Get());
                    ID3D11ShaderResourceView* srvs[3] = {
                        albSrv,
                        matNrm ? matNrm : m_flatNormalSrv.Get(),
                        matMr  ? matMr  : m_whiteSrv.Get(),
                    };
                    context->PSSetShaderResources(0, 3, srvs);
                } else {
                    ID3D11ShaderResourceView* srvs[3] = {
                        m_whiteSrv.Get(),
                        m_flatNormalSrv.Get(),
                        m_whiteSrv.Get(),
                    };
                    context->PSSetShaderResources(0, 3, srvs);
                }

                const UINT matGpuIdx = registerMaterial(slotMat);
                const float dither   = slotMat ? slotMat->hologramDither : 0.45f;

                SetPerObjectConstants(
                    context,
                    world,
                    worldInvT,
                    finalAlbedo,
                    finalMetallic,
                    finalRoughness,
                    effectiveMatId, lightingId, outlineMask,
                    false,
                    ctx.debugShowUv ? 2u : (useTextures ? 1u : 0u),
                    dither,
                    matGpuIdx,
                    entityId,
                    slotMat ? slotMat->uvScale  : (modelMat ? modelMat->uvScale  : XMFLOAT2(1.0f, 1.0f)),
                    slotMat ? slotMat->uvOffset : (modelMat ? modelMat->uvOffset : XMFLOAT2(0.0f, 0.0f))
                );
                mesh->DrawSubMesh(context, sub);
            }
        } else {
            const Material* slotMat = resolveSlotMaterial(0);
            if (slotMat && slotMat->transparent) {
                return;
            }
            const UINT effectiveMatId = slotMat ? static_cast<UINT>(slotMat->shadingModel) : materialId;
            const XMFLOAT3 finalAlbedo = slotMat
                ? XMFLOAT3(slotMat->baseColor.x * albedo.x, slotMat->baseColor.y * albedo.y, slotMat->baseColor.z * albedo.z)
                : albedo;
            const float finalMetallic  = slotMat ? (slotMat->metallic * metallic)   : metallic;
            const float finalRoughness = slotMat ? (slotMat->roughness * roughness) : roughness;

            ID3D11ShaderResourceView* matAlb = (slotMat && slotMat->albedoSrv) ? slotMat->albedoSrv.Get() : nullptr;
            ID3D11ShaderResourceView* albSrv = useTextures
                ? (overrideAlbedoSrv ? overrideAlbedoSrv : (matAlb ? matAlb : m_whiteSrv.Get()))
                : m_whiteSrv.Get();
            ID3D11ShaderResourceView* srvs[3] = {
                albSrv,
                (useTextures && slotMat && slotMat->normalSrv) ? slotMat->normalSrv.Get() : m_flatNormalSrv.Get(),
                (useTextures && slotMat && slotMat->metallicRoughnessSrv) ? slotMat->metallicRoughnessSrv.Get() : m_whiteSrv.Get(),
            };
            context->PSSetShaderResources(0, 3, srvs);
            const UINT matGpuIdx = registerMaterial(slotMat);
            const float dither   = slotMat ? slotMat->hologramDither : 0.45f;
            SetPerObjectConstants(
                context,
                world,
                worldInvT,
                finalAlbedo,
                finalMetallic,
                finalRoughness,
                effectiveMatId, lightingId, outlineMask,
                useChecker,
                ctx.debugShowUv ? 2u : ((useTextures && (overrideAlbedoSrv || matAlb)) ? 1u : 0u),
                dither,
                matGpuIdx,
                entityId,
                slotMat ? slotMat->uvScale  : XMFLOAT2(1.0f, 1.0f),
                slotMat ? slotMat->uvOffset : XMFLOAT2(0.0f, 0.0f)
            );
            mesh->Draw(context);
        }
    };

    ctx.gbufferDrawnCount  = 0;
    ctx.gbufferCulledCount = 0;

    if (ctx.scene) {
        const Frustum cameraFrustum = Frustum::FromViewProj(vpMat);
        for (EntityId id : ctx.scene->GetEntities()) {
            if (!ctx.scene->IsActiveInHierarchy(id)) {
                continue;
            }
            const auto* mr = ctx.scene->GetMeshRenderer(id);
            const auto* tr = ctx.scene->GetTransform(id);
            if (!mr || !tr || !mr->mesh || !mr->mesh->IsValid()) {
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

            const bool isAnimated = (anim && !anim->boneMatrices.empty());
            if (ctx.frustumCullingEnabled && !isAnimated) {
                if (!cameraFrustum.IntersectsAABB(
                    mr->mesh->GetBoundsCenter(),
                    mr->mesh->GetBoundsExtents(),
                    XMLoadFloat4x4(worldPtr))) {
                    ++ctx.gbufferCulledCount;
                    continue;
                }
            }
            ++ctx.gbufferDrawnCount;

            if (anim && !anim->boneMatrices.empty()) {
                boneCb.hasSkinning = 1u;
                const size_t cnt = (std::min)(anim->boneMatrices.size(), static_cast<size_t>(256));
                for (size_t bi = 0; bi < cnt; ++bi) {
                    boneCb.boneMatrices[bi] = anim->boneMatrices[bi];
                }
                Dx11Helpers::UpdateConstantBuffer(context, m_boneCB.Get(), boneCb);
                lastWasSkinned = true;
            } else if (lastWasSkinned) {
                boneCb.hasSkinning = 0u;
                Dx11Helpers::UpdateConstantBuffer(context, m_boneCB.Get(), boneCb);
                lastWasSkinned = false;
            }

            drawSingleRenderer(
                mr->mesh,
                &mr->materials,
                mr->overrideAlbedoSrv.Get(),
                *worldPtr,
                *worldInvTPtr,
                mr->albedo,
                mr->metallic,
                mr->roughness,
                mr->materialId,
                mr->lightingId,
                mr->outlineMask,
                mr->useChecker,
                mr->useTextures,
                static_cast<UINT>(id)
            );
        }
    } else {
        XMFLOAT4X4 idMat{};
        XMStoreFloat4x4(&idMat, XMMatrixIdentity());
        drawSingleRenderer(
            ctx.sphereMesh, nullptr, nullptr, idMat, idMat,
            ctx.sphereAlbedo, ctx.sphereMetallic, ctx.sphereRoughness,
            1, 1, 1, false, false, 0u
        );
    }

    ctx.ClearBindings();
}
