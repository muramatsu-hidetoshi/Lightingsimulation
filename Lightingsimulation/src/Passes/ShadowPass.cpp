#include "ShadowPass.h"
#include "../Graphics/RenderContext.h"
#include "../Graphics/Dx11Helpers.h"
#include "../Graphics/Frustum.h"
#include "../Graphics/Mesh.h"
#include "../Scene/Scene.h"
#include <algorithm>
#include <cmath>

using namespace DirectX;

bool ShadowPass::Initialize(ID3D11Device* device) {
    if (!m_vs.InitVertexShader(device, "shaders/Shadow.hlsl", "VSMain")) {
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

    if (!Dx11Helpers::CreateDynamicConstantBuffer<ShadowCB>(device, m_constantBuffer) ||
        !Dx11Helpers::CreateDynamicConstantBuffer<BoneCB>(device, m_boneCB)) {
        return false;
    }

    D3D11_RASTERIZER_DESC rsDesc{};
    rsDesc.FillMode             = D3D11_FILL_SOLID;
    rsDesc.CullMode             = D3D11_CULL_BACK;
    rsDesc.DepthClipEnable      = TRUE;
    rsDesc.DepthBias            = 1200;
    rsDesc.SlopeScaledDepthBias = 1.5f;
    rsDesc.DepthBiasClamp       = 0.0f;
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

    return true;
}

void ShadowPass::UpdateShaders(ID3D11Device* device) {
    m_vs.Update(device);
}

void ShadowPass::Execute(RenderContext& ctx) {
    ctx.shadowEnabled     = enabled;
    ctx.shadowDrawnCount  = 0;
    ctx.shadowCulledCount = 0;
    if (!ctx.context || !ctx.shadowMap.GetDsv()) {
        return;
    }

    ID3D11DeviceContext* context = ctx.context;
    if (!enabled) {
        if (ID3D11DepthStencilView* dsv0 = ctx.shadowMap.GetSliceDsv(0)) {
            context->ClearDepthStencilView(dsv0, D3D11_CLEAR_DEPTH, 1.0f, 0);
        }
        ctx.shadowMap.UpdatePreview(context);
        ctx.ClearBindings();
        return;
    }

    D3D11_VIEWPORT vp{};
    vp.Width    = static_cast<float>(ctx.shadowMapSize);
    vp.Height   = static_cast<float>(ctx.shadowMapSize);
    vp.MaxDepth = 1.0f;
    context->RSSetViewports(1, &vp);
    context->RSSetState(m_rasterizerState.Get());
    context->OMSetDepthStencilState(m_depthStencilState.Get(), 0);

    context->IASetInputLayout(m_inputLayout.Get());
    context->VSSetShader(m_vs.GetVertexShader(), nullptr, 0);
    context->PSSetShader(nullptr, nullptr, 0);

    ID3D11Buffer* vsCBs[2] = { m_constantBuffer.Get(), m_boneCB.Get() };
    context->VSSetConstantBuffers(0, 2, vsCBs);

    BoneCB boneCb{};
    Dx11Helpers::UpdateConstantBuffer(context, m_boneCB.Get(), boneCb);
    bool lastWasSkinned = false;

    auto renderSceneCasters = [&](const XMMATRIX& lightVp) {
        auto drawCaster = [&](const Mesh* mesh, const XMMATRIX& world) {
            if (!mesh) {
                return;
            }
            ShadowCB cb{};
            XMStoreFloat4x4(&cb.lightViewProj, lightVp);
            XMStoreFloat4x4(&cb.world, world);
            Dx11Helpers::UpdateConstantBuffer(context, m_constantBuffer.Get(), cb);
            mesh->Draw(context);
        };

        if (ctx.scene) {
            const Frustum lightFrustum = Frustum::FromViewProj(lightVp);
            for (EntityId id : ctx.scene->GetEntities()) {
                if (!ctx.scene->IsActiveInHierarchy(id)) {
                    continue;
                }
                const auto* mr = ctx.scene->GetMeshRenderer(id);
                const auto* tr = ctx.scene->GetTransform(id);
                if (!mr || !tr || !mr->castShadow || !mr->mesh || !mr->mesh->IsValid()) {
                    continue;
                }

                const XMFLOAT4X4* worldPtr = &tr->worldMatrix;
                const AnimatorComponent* anim = nullptr;
                if (mr->mesh->IsSkinned() && mr->animatorEntity != kInvalidEntity) {
                    anim = ctx.scene->GetAnimator(mr->animatorEntity);
                    if (const auto* animTr = ctx.scene->GetTransform(mr->animatorEntity)) {
                        worldPtr = &animTr->worldMatrix;
                    }
                }

                const bool isAnimated = (anim && !anim->boneMatrices.empty());
                if (ctx.frustumCullingEnabled && !isAnimated) {
                    if (!lightFrustum.IntersectsAABB(
                        mr->mesh->GetBoundsCenter(),
                        mr->mesh->GetBoundsExtents(),
                        XMLoadFloat4x4(worldPtr))) {
                        ++ctx.shadowCulledCount;
                        continue;
                    }
                }
                ++ctx.shadowDrawnCount;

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

                drawCaster(mr->mesh, XMLoadFloat4x4(worldPtr));
            }
        } else {
            drawCaster(ctx.sphereMesh, XMMatrixTranslation(0.0f, 0.6f, 0.0f));
            drawCaster(ctx.planeMesh, XMMatrixIdentity());
        }
    };

    auto computeDirViewProj = [](const XMFLOAT3& dirFloat) -> XMMATRIX {
        const XMVECTOR lightDir = XMVector3Normalize(XMLoadFloat3(&dirFloat));
        const XMVECTOR lightPos = XMVectorScale(lightDir, -15.0f);
        const XMVECTOR target   = XMVectorZero();
        XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        if (std::abs(XMVectorGetY(lightDir)) > 0.99f) {
            up = XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f);
        }
        return XMMatrixMultiply(
            XMMatrixLookAtLH(lightPos, target, up),
            XMMatrixOrthographicLH(12.0f, 12.0f, 0.1f, 35.0f));
    };

    auto computeSpotViewProj = [](const LightData& light) -> XMMATRIX {
        const XMVECTOR pos = XMLoadFloat3(&light.position);
        const XMVECTOR dir = XMVector3Normalize(XMLoadFloat3(&light.direction));
        XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        if (std::abs(XMVectorGetY(dir)) > 0.99f) {
            up = XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f);
        }
        float fov = XMConvertToRadians(120.0f);
        if (light.type == static_cast<uint32_t>(LightType::Spot) ||
            light.type == static_cast<uint32_t>(LightType::Projector)) {
            const float halfAngle = std::acosf(std::clamp(light.outerCos, -0.999f, 0.999f));
            fov = std::clamp(halfAngle * 2.0f, 0.1f, XM_PI - 0.05f);
        }
        const float farZ = (std::max)(light.range, 0.5f);
        return XMMatrixMultiply(
            XMMatrixLookAtLH(pos, XMVectorAdd(pos, dir), up),
            XMMatrixPerspectiveFovLH(fov, 1.0f, 0.1f, farZ));
    };

    auto computePointFaceViewProj = [](const LightData& light, UINT face) -> XMMATRIX {
        static constexpr XMFLOAT3 kFaceDirs[6] = {
            {  1.0f,  0.0f,  0.0f }, // +X
            { -1.0f,  0.0f,  0.0f }, // -X
            {  0.0f,  1.0f,  0.0f }, // +Y
            {  0.0f, -1.0f,  0.0f }, // -Y
            {  0.0f,  0.0f,  1.0f }, // +Z
            {  0.0f,  0.0f, -1.0f }, // -Z
        };
        static constexpr XMFLOAT3 kFaceUps[6] = {
            { 0.0f, 1.0f,  0.0f }, // +X
            { 0.0f, 1.0f,  0.0f }, // -X
            { 0.0f, 0.0f, -1.0f }, // +Y
            { 0.0f, 0.0f,  1.0f }, // -Y
            { 0.0f, 1.0f,  0.0f }, // +Z
            { 0.0f, 1.0f,  0.0f }, // -Z
        };
        const XMVECTOR pos    = XMLoadFloat3(&light.position);
        const XMVECTOR target = XMVectorAdd(pos, XMLoadFloat3(&kFaceDirs[face]));
        const XMVECTOR up     = XMLoadFloat3(&kFaceUps[face]);
        const float    farZ   = (std::max)(light.range, 0.5f);
        return XMMatrixMultiply(
            XMMatrixLookAtLH(pos, target, up),
            XMMatrixPerspectiveFovLH(XM_PIDIV2, 1.0f, 0.1f, farZ));
    };

    auto computeCascadeViewProj = [&](const XMFLOAT3& dirFloat, float splitNear, float splitFar) -> XMMATRIX {
        const XMMATRIX invProj = XMMatrixInverse(nullptr, XMLoadFloat4x4(&ctx.proj));
        const XMMATRIX invView = XMMatrixInverse(nullptr, XMLoadFloat4x4(&ctx.view));

        static constexpr XMFLOAT2 kNdcCorners[4] = {
            { -1.0f,  1.0f },
            {  1.0f,  1.0f },
            { -1.0f, -1.0f },
            {  1.0f, -1.0f },
        };
        XMVECTOR cornersW[8]{};
        XMVECTOR centerW = XMVectorZero();
        for (int i = 0; i < 4; ++i) {
            const XMVECTOR farClip = XMVectorSet(kNdcCorners[i].x, kNdcCorners[i].y, 1.0f, 1.0f);
            XMVECTOR rayView = XMVector3TransformCoord(farClip, invProj);
            const float rz = (std::max)(XMVectorGetZ(rayView), 1e-4f);
            const XMVECTOR pNearV = XMVectorScale(rayView, splitNear / rz);
            const XMVECTOR pFarV  = XMVectorScale(rayView, splitFar / rz);
            cornersW[i]     = XMVector3TransformCoord(pNearV, invView);
            cornersW[i + 4] = XMVector3TransformCoord(pFarV, invView);
            centerW = XMVectorAdd(centerW, cornersW[i]);
            centerW = XMVectorAdd(centerW, cornersW[i + 4]);
        }
        centerW = XMVectorScale(centerW, 1.0f / 8.0f);

        float radius = 0.0f;
        for (int i = 0; i < 8; ++i) {
            const float d = XMVectorGetX(XMVector3Length(XMVectorSubtract(cornersW[i], centerW)));
            radius = (std::max)(radius, d);
        }
        radius = std::ceil(radius * 16.0f) / 16.0f;

        const XMVECTOR lightDir = XMVector3Normalize(XMLoadFloat3(&dirFloat));
        XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        if (std::abs(XMVectorGetY(lightDir)) > 0.99f) {
            up = XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f);
        }

        const float texelSize = (radius * 2.0f) / static_cast<float>((std::max)(ctx.shadowMapSize, 1u));
        const XMMATRIX rawLightView = XMMatrixLookAtLH(
            XMVectorSubtract(centerW, XMVectorScale(lightDir, radius + 25.0f)),
            centerW,
            up
        );
        XMVECTOR centerLS = XMVector3TransformCoord(centerW, rawLightView);
        const float snapX = std::floor(XMVectorGetX(centerLS) / texelSize) * texelSize - XMVectorGetX(centerLS);
        const float snapY = std::floor(XMVectorGetY(centerLS) / texelSize) * texelSize - XMVectorGetY(centerLS);

        const XMMATRIX lightView = XMMatrixMultiply(rawLightView, XMMatrixTranslation(snapX, snapY, 0.0f));
        const XMMATRIX lightProj = XMMatrixOrthographicOffCenterLH(
            -radius, radius, -radius, radius, 0.1f, radius * 2.0f + 50.0f
        );
        return XMMatrixMultiply(lightView, lightProj);
    };

    bool renderedAny = false;
    for (const LightData& light : ctx.lights) {
        if (light.shadowIndex < 0 || static_cast<size_t>(light.shadowIndex) >= RenderContext::kMaxShadowMaps) {
            continue;
        }
        const UINT baseSlot  = static_cast<UINT>(light.shadowIndex);
        const bool isOmni    = (light.type == static_cast<uint32_t>(LightType::Point) ||
                                light.type == static_cast<uint32_t>(LightType::AreaSphere));
        const bool isMainCsm = (light.type == static_cast<uint32_t>(LightType::Directional) &&
                                ctx.sunShadowIndex == static_cast<int>(baseSlot) &&
                                ctx.sunCascadeCount > 1);
        const UINT faceCount = isOmni ? 6u : (isMainCsm ? static_cast<UINT>(ctx.sunCascadeCount) : 1u);

        if (isMainCsm) {
            XMStoreFloat4x4(&ctx.lightViewProj, computeDirViewProj(light.direction));
        }

        for (UINT face = 0; face < faceCount; ++face) {
            const UINT slot = baseSlot + face;
            if (slot >= RenderContext::kMaxShadowMaps) {
                break;
            }
            ID3D11DepthStencilView* dsv = ctx.shadowMap.GetSliceDsv(slot);
            if (!dsv) {
                continue;
            }

            XMMATRIX lightVp{};
            if (isOmni) {
                lightVp = computePointFaceViewProj(light, face);
            } else if (isMainCsm) {
                lightVp = computeCascadeViewProj(light.direction, ctx.csmSplits[face], ctx.csmSplits[face + 1]);
            } else if (light.type == static_cast<uint32_t>(LightType::Directional)) {
                lightVp = computeDirViewProj(light.direction);
            } else {
                lightVp = computeSpotViewProj(light);
            }

            XMStoreFloat4x4(&ctx.shadowViewProjs[slot], lightVp);
            if (!isMainCsm && (ctx.sunShadowIndex == static_cast<int>(slot) || (!renderedAny && slot == 0))) {
                XMStoreFloat4x4(&ctx.lightViewProj, lightVp);
            }

            context->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);
            context->OMSetRenderTargets(0, nullptr, dsv);
            renderSceneCasters(lightVp);
            renderedAny = true;
        }
    }

    if (!renderedAny && !ctx.scene) {
        if (ID3D11DepthStencilView* dsv0 = ctx.shadowMap.GetSliceDsv(0)) {
            const XMMATRIX lightVp = computeDirViewProj(ctx.lightDir);
            XMStoreFloat4x4(&ctx.shadowViewProjs[0], lightVp);
            XMStoreFloat4x4(&ctx.lightViewProj, lightVp);
            context->ClearDepthStencilView(dsv0, D3D11_CLEAR_DEPTH, 1.0f, 0);
            context->OMSetRenderTargets(0, nullptr, dsv0);
            renderSceneCasters(lightVp);
        }
    }

    ctx.shadowMap.UpdatePreview(context);
    ctx.ClearBindings();
}
