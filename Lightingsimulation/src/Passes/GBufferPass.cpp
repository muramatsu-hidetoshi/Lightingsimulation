#include "GBufferPass.h"
#include "../Graphics/RenderContext.h"
#include "../Graphics/Dx11Helpers.h"
#include "../Graphics/Mesh.h"
#include "../Scene/Scene.h"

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
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, offsetof(Vertex, position), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT,    0, offsetof(Vertex, normal),   D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, offsetof(Vertex, uv),       D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TANGENT",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(Vertex, tangent),  D3D11_INPUT_PER_VERTEX_DATA, 0 },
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
        !Dx11Helpers::CreateDynamicConstantBuffer<PerObjectCB>(device, m_perObjectCB)) {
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
    bool useTextures
) {
    PerObjectCB obj{};
    obj.world             = world;
    obj.worldInvTranspose = worldInvTranspose;
    obj.albedoMetallic    = { albedo.x, albedo.y, albedo.z, metallic };
    obj.roughness         = roughness;
    obj.materialId        = materialId;
    obj.lightingId        = lightingId;
    obj.outlineMask       = outlineMask;
    obj.useChecker        = useChecker ? 1u : 0u;
    obj.useTextures       = useTextures ? 1u : 0u;
    Dx11Helpers::UpdateConstantBuffer(context, m_perObjectCB.Get(), obj);
}

void GBufferPass::Execute(RenderContext& ctx) {
    if (!enabled || !ctx.context) {
        return;
    }

    ID3D11DeviceContext* context = ctx.context;

    ID3D11RenderTargetView* rtvs[3] = {
        ctx.rt0AlbedoMetallic.GetRtv(),
        ctx.rt1NormalRoughness.GetRtv(),
        ctx.rt2Ids.GetRtv(),
    };
    ID3D11DepthStencilView* dsv = ctx.depth.GetDsv();

    constexpr float clearZero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    context->ClearRenderTargetView(rtvs[0], clearZero);
    context->ClearRenderTargetView(rtvs[1], clearZero);
    context->ClearRenderTargetView(rtvs[2], clearZero);
    context->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

    context->OMSetRenderTargets(3, rtvs, dsv);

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

    ID3D11Buffer* vsCBs[2] = { m_perFrameCB.Get(), m_perObjectCB.Get() };
    ID3D11Buffer* psCBs[1] = { m_perObjectCB.Get() };
    context->VSSetConstantBuffers(0, 2, vsCBs);
    context->PSSetConstantBuffers(1, 1, psCBs);

    ID3D11SamplerState* samp = m_linearWrapSampler.Get();
    context->PSSetSamplers(0, 1, &samp);

    auto drawSingleRenderer = [&](
        const Mesh* mesh,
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
        bool overrideMat
    ) {
        if (!mesh || !mesh->IsValid()) {
            return;
        }
        const auto& subMeshes = mesh->GetSubMeshes();
        const auto& materials = mesh->GetMaterials();

        if (useTextures && !overrideMat && !subMeshes.empty()) {
            mesh->BindBuffers(context);
            for (const SubMesh& sub : subMeshes) {
                const ModelMaterial* mat = (sub.materialIndex < materials.size()) ? &materials[sub.materialIndex] : nullptr;
                ID3D11ShaderResourceView* srvs[3] = {
                    (mat && mat->albedoSrv)            ? mat->albedoSrv.Get()            : m_whiteSrv.Get(),
                    (mat && mat->normalSrv)            ? mat->normalSrv.Get()            : m_flatNormalSrv.Get(),
                    (mat && mat->metallicRoughnessSrv) ? mat->metallicRoughnessSrv.Get() : m_whiteSrv.Get(),
                };
                context->PSSetShaderResources(0, 3, srvs);

                SetPerObjectConstants(
                    context,
                    world,
                    worldInvT,
                    mat ? mat->baseColor : XMFLOAT3(1.0f, 1.0f, 1.0f),
                    mat ? mat->metallicFactor : 1.0f,
                    mat ? mat->roughnessFactor : 1.0f,
                    materialId, lightingId, outlineMask,
                    false,
                    true
                );
                mesh->DrawSubMesh(context, sub);
            }
        } else {
            ID3D11ShaderResourceView* srvs[3] = { m_whiteSrv.Get(), m_flatNormalSrv.Get(), m_whiteSrv.Get() };
            context->PSSetShaderResources(0, 3, srvs);
            SetPerObjectConstants(
                context,
                world,
                worldInvT,
                albedo,
                metallic,
                roughness,
                materialId, lightingId, outlineMask,
                useChecker,
                false
            );
            mesh->Draw(context);
        }
    };

    if (ctx.scene) {
        for (EntityId id : ctx.scene->GetEntities()) {
            if (!ctx.scene->IsActiveInHierarchy(id)) {
                continue;
            }
            const auto* mr = ctx.scene->GetMeshRenderer(id);
            const auto* tr = ctx.scene->GetTransform(id);
            if (!mr || !tr) {
                continue;
            }
            drawSingleRenderer(
                mr->mesh,
                tr->worldMatrix,
                tr->worldInvTranspose,
                mr->albedo,
                mr->metallic,
                mr->roughness,
                mr->materialId,
                mr->lightingId,
                mr->outlineMask,
                mr->useChecker,
                mr->useTextures,
                mr->overrideMaterial
            );
        }
    } else {
        XMFLOAT4X4 idMat{};
        XMStoreFloat4x4(&idMat, XMMatrixIdentity());
        drawSingleRenderer(
            ctx.sphereMesh, idMat, idMat,
            ctx.sphereAlbedo, ctx.sphereMetallic, ctx.sphereRoughness,
            1, 1, 1, false, false, false
        );
    }

    ctx.ClearBindings();
}
