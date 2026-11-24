#include "ShadowPass.h"
#include "../Graphics/RenderContext.h"
#include "../Graphics/Dx11Helpers.h"
#include "../Graphics/Mesh.h"
#include "../Scene/Scene.h"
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
    ctx.shadowEnabled = enabled;
    if (!ctx.context || !ctx.shadowMap.GetDsv()) {
        return;
    }

    ID3D11DeviceContext*    context = ctx.context;
    ID3D11DepthStencilView* dsv     = ctx.shadowMap.GetDsv();
    context->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);

    if (!enabled) {
        ctx.ClearBindings();
        return;
    }

    const XMVECTOR lightDir = XMVector3Normalize(XMLoadFloat3(&ctx.lightDir));
    const XMVECTOR lightPos = XMVectorScale(lightDir, -15.0f);
    const XMVECTOR target   = XMVectorZero();

    // ライト方向が真下に近い場合は Z 軸を Up に退避
    XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    if (std::abs(XMVectorGetY(lightDir)) > 0.99f) {
        up = XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f);
    }

    const XMMATRIX lightView = XMMatrixLookAtLH(lightPos, target, up);
    const XMMATRIX lightProj = XMMatrixOrthographicLH(12.0f, 12.0f, 0.1f, 35.0f);
    const XMMATRIX lightVp   = XMMatrixMultiply(lightView, lightProj);
    XMStoreFloat4x4(&ctx.lightViewProj, lightVp);

    context->OMSetRenderTargets(0, nullptr, dsv);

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
        for (EntityId id : ctx.scene->GetEntities()) {
            if (!ctx.scene->IsActiveInHierarchy(id)) {
                continue;
            }
            const auto* mr = ctx.scene->GetMeshRenderer(id);
            const auto* tr = ctx.scene->GetTransform(id);
            if (!mr || !tr || !mr->castShadow) {
                continue;
            }

            const XMFLOAT4X4* worldPtr = &tr->worldMatrix;
            const AnimatorComponent* anim = nullptr;
            if (mr->mesh && mr->mesh->IsSkinned() && mr->animatorEntity != kInvalidEntity) {
                anim = ctx.scene->GetAnimator(mr->animatorEntity);
                if (const auto* animTr = ctx.scene->GetTransform(mr->animatorEntity)) {
                    worldPtr = &animTr->worldMatrix;
                }
            }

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

    ctx.ClearBindings();
}
