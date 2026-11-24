#include "IBLResources.h"
#include "Dx11Helpers.h"
#include "stb_image.h"
#include <d3dcompiler.h>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

using namespace DirectX;
using Microsoft::WRL::ComPtr;

namespace {

struct alignas(16) BakeCB {
    UINT     size;
    float    roughness;
    XMFLOAT2 pad;
    XMFLOAT3 sunDir;
    float    pad2;
};

std::filesystem::path ResolveIBLShaderPath() {
    const std::filesystem::path p("shaders/IBLBake.hlsl");
    if (std::filesystem::exists(p)) {
        return p;
    }
    const std::filesystem::path fallback("../.." / p);
    return std::filesystem::exists(fallback) ? fallback : p;
}

bool CompileComputeShader(
    ID3D11Device* device,
    const std::filesystem::path& path,
    const char* entryPoint,
    ComPtr<ID3D11ComputeShader>& outCs
) {
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(_DEBUG)
    flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#endif
    ComPtr<ID3DBlob> blob;
    ComPtr<ID3DBlob> err;
    if (FAILED(D3DCompileFromFile(
        path.c_str(),
        nullptr,
        D3D_COMPILE_STANDARD_FILE_INCLUDE,
        entryPoint,
        "cs_5_0",
        flags,
        0,
        &blob,
        &err
    ))) {
        return false;
    }
    return SUCCEEDED(device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &outCs));
}

bool CreateCubeTexture(
    ID3D11Device* device,
    UINT size,
    UINT mipLevels,
    ComPtr<ID3D11Texture2D>& outTex,
    ComPtr<ID3D11ShaderResourceView>& outSrv
) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width            = size;
    desc.Height           = size;
    desc.MipLevels        = mipLevels;
    desc.ArraySize        = 6;
    desc.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
    desc.SampleDesc.Count = 1;
    desc.Usage            = D3D11_USAGE_DEFAULT;
    desc.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    desc.MiscFlags        = D3D11_RESOURCE_MISC_TEXTURECUBE;

    if (FAILED(device->CreateTexture2D(&desc, nullptr, &outTex))) {
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format                      = desc.Format;
    srvDesc.ViewDimension               = D3D11_SRV_DIMENSION_TEXTURECUBE;
    srvDesc.TextureCube.MipLevels       = mipLevels;
    srvDesc.TextureCube.MostDetailedMip = 0;
    return SUCCEEDED(device->CreateShaderResourceView(outTex.Get(), &srvDesc, &outSrv));
}

bool CreateCubeUav(ID3D11Device* device, ID3D11Texture2D* tex, UINT mipSlice, ComPtr<ID3D11UnorderedAccessView>& outUav) {
    D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
    uavDesc.Format                         = DXGI_FORMAT_R16G16B16A16_FLOAT;
    uavDesc.ViewDimension                  = D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
    uavDesc.Texture2DArray.MipSlice        = mipSlice;
    uavDesc.Texture2DArray.FirstArraySlice = 0;
    uavDesc.Texture2DArray.ArraySize       = 6;
    return SUCCEEDED(device->CreateUnorderedAccessView(tex, &uavDesc, &outUav));
}

void ClearCsState(ID3D11DeviceContext* context) {
    ID3D11ShaderResourceView*  nullSrvs[2] = { nullptr, nullptr };
    ID3D11UnorderedAccessView* nullUavs[2] = { nullptr, nullptr };
    context->CSSetShaderResources(0, 2, nullSrvs);
    context->CSSetUnorderedAccessViews(0, 2, nullUavs, nullptr);
    context->CSSetShader(nullptr, nullptr, 0);
}

} // namespace

bool IBLResources::Initialize(ID3D11Device* device, ID3D11DeviceContext* context) {
    if (!device || !context) {
        return false;
    }

    const std::filesystem::path shaderPath = ResolveIBLShaderPath();
    ComPtr<ID3D11ComputeShader> csBrdfLut;
    if (!CompileComputeShader(device, shaderPath, "CSGenerateEnvCube", m_csEnv) ||
        !CompileComputeShader(device, shaderPath, "CSEquirectToCube", m_csEquirect) ||
        !CompileComputeShader(device, shaderPath, "CSGenerateIrradiance", m_csIrradiance) ||
        !CompileComputeShader(device, shaderPath, "CSGeneratePrefilter", m_csPrefilter) ||
        !CompileComputeShader(device, shaderPath, "CSGenerateBrdfLUT", csBrdfLut)) {
        return false;
    }

    if (!Dx11Helpers::CreateDynamicConstantBuffer<BakeCB>(device, m_bakeCB)) {
        return false;
    }

    D3D11_SAMPLER_DESC sampDesc{};
    sampDesc.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    if (FAILED(device->CreateSamplerState(&sampDesc, &m_linearClamp))) {
        return false;
    }

    if (!CreateCubeTexture(device, kEnvSize, 1, m_envTex, m_envSrv) ||
        !CreateCubeTexture(device, kIrradianceSize, 1, m_irradianceTex, m_irradianceSrv) ||
        !CreateCubeTexture(device, kEnvSize, kPrefilterMipLevels, m_prefilterTex, m_prefilterSrv)) {
        return false;
    }

    D3D11_TEXTURE2D_DESC lutDesc{};
    lutDesc.Width            = kBrdfLutSize;
    lutDesc.Height           = kBrdfLutSize;
    lutDesc.MipLevels        = 1;
    lutDesc.ArraySize        = 1;
    lutDesc.Format           = DXGI_FORMAT_R16G16_FLOAT;
    lutDesc.SampleDesc.Count = 1;
    lutDesc.Usage            = D3D11_USAGE_DEFAULT;
    lutDesc.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    ComPtr<ID3D11Texture2D> brdfLutTex;
    if (FAILED(device->CreateTexture2D(&lutDesc, nullptr, &brdfLutTex)) ||
        FAILED(device->CreateShaderResourceView(brdfLutTex.Get(), nullptr, &m_brdfLutSrv))) {
        return false;
    }
    ComPtr<ID3D11UnorderedAccessView> lutUav;
    if (FAILED(device->CreateUnorderedAccessView(brdfLutTex.Get(), nullptr, &lutUav))) {
        return false;
    }

    // 初回のみプロシージャル環境 + BRDF LUT をベイク
    if (!ResetToProcedural(device, context)) {
        return false;
    }

    ID3D11Buffer*       cbPtr   = m_bakeCB.Get();
    ID3D11SamplerState* sampPtr = m_linearClamp.Get();
    context->CSSetConstantBuffers(0, 1, &cbPtr);
    context->CSSetSamplers(0, 1, &sampPtr);

    BakeCB cb{ kBrdfLutSize, 0.0f, {}, {}, 0.0f };
    Dx11Helpers::UpdateConstantBuffer(context, m_bakeCB.Get(), cb);

    ID3D11UnorderedAccessView* uavPtr = lutUav.Get();
    context->CSSetShader(csBrdfLut.Get(), nullptr, 0);
    context->CSSetUnorderedAccessViews(1, 1, &uavPtr, nullptr);
    context->Dispatch(kBrdfLutSize / 8, kBrdfLutSize / 8, 1);
    ClearCsState(context);

    return true;
}

bool IBLResources::ResetToProcedural(ID3D11Device* device, ID3D11DeviceContext* context, const XMFLOAT3& sunDir) {
    if (!device || !context || !m_csEnv || !m_envTex) {
        return false;
    }

    ComPtr<ID3D11UnorderedAccessView> uav;
    if (!CreateCubeUav(device, m_envTex.Get(), 0, uav)) {
        return false;
    }

    ID3D11Buffer*       cbPtr   = m_bakeCB.Get();
    ID3D11SamplerState* sampPtr = m_linearClamp.Get();
    context->CSSetConstantBuffers(0, 1, &cbPtr);
    context->CSSetSamplers(0, 1, &sampPtr);

    BakeCB cb{ kEnvSize, 0.0f, {}, sunDir, 0.0f };
    Dx11Helpers::UpdateConstantBuffer(context, m_bakeCB.Get(), cb);

    ID3D11UnorderedAccessView* uavPtr = uav.Get();
    context->CSSetShader(m_csEnv.Get(), nullptr, 0);
    context->CSSetUnorderedAccessViews(0, 1, &uavPtr, nullptr);
    context->Dispatch(kEnvSize / 8, kEnvSize / 8, 6);
    ClearCsState(context);

    m_currentPath.clear();
    return BakeIrradianceAndPrefilter(device, context);
}

bool IBLResources::LoadFromHdr(ID3D11Device* device, ID3D11DeviceContext* context, const std::string& filePath) {
    if (!device || !context || !m_csEquirect || !m_envTex || filePath.empty()) {
        return false;
    }

    FILE* fp = nullptr;
    const std::filesystem::path u8p(std::u8string_view(reinterpret_cast<const char8_t*>(filePath.data()), filePath.size()));
    if (_wfopen_s(&fp, u8p.c_str(), L"rb") != 0 || !fp) {
        const std::filesystem::path p(filePath);
        if (_wfopen_s(&fp, p.c_str(), L"rb") != 0 || !fp) {
            return false;
        }
    }

    int w = 0, h = 0, comp = 0;
    stbi_set_flip_vertically_on_load(0);
    float* pixels = stbi_loadf_from_file(fp, &w, &h, &comp, 4);
    std::fclose(fp);

    if (!pixels || w <= 0 || h <= 0) {
        if (pixels) {
            stbi_image_free(pixels);
        }
        return false;
    }

    D3D11_TEXTURE2D_DESC eqDesc{};
    eqDesc.Width            = static_cast<UINT>(w);
    eqDesc.Height           = static_cast<UINT>(h);
    eqDesc.MipLevels        = 1;
    eqDesc.ArraySize        = 1;
    eqDesc.Format           = DXGI_FORMAT_R32G32B32A32_FLOAT;
    eqDesc.SampleDesc.Count = 1;
    eqDesc.Usage            = D3D11_USAGE_IMMUTABLE;
    eqDesc.BindFlags        = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData{};
    initData.pSysMem     = pixels;
    initData.SysMemPitch = static_cast<UINT>(w) * 4 * sizeof(float);

    ComPtr<ID3D11Texture2D>          eqTex;
    ComPtr<ID3D11ShaderResourceView> eqSrv;
    const HRESULT texHr = device->CreateTexture2D(&eqDesc, &initData, &eqTex);
    stbi_image_free(pixels);

    if (FAILED(texHr) || FAILED(device->CreateShaderResourceView(eqTex.Get(), nullptr, &eqSrv))) {
        return false;
    }

    ComPtr<ID3D11UnorderedAccessView> uav;
    if (!CreateCubeUav(device, m_envTex.Get(), 0, uav)) {
        return false;
    }

    ID3D11Buffer*       cbPtr   = m_bakeCB.Get();
    ID3D11SamplerState* sampPtr = m_linearClamp.Get();
    context->CSSetConstantBuffers(0, 1, &cbPtr);
    context->CSSetSamplers(0, 1, &sampPtr);

    BakeCB cb{ kEnvSize, 0.0f, {}, {}, 0.0f };
    Dx11Helpers::UpdateConstantBuffer(context, m_bakeCB.Get(), cb);

    ID3D11ShaderResourceView*  srvPtr = eqSrv.Get();
    ID3D11UnorderedAccessView* uavPtr = uav.Get();
    context->CSSetShader(m_csEquirect.Get(), nullptr, 0);
    context->CSSetShaderResources(1, 1, &srvPtr);
    context->CSSetUnorderedAccessViews(0, 1, &uavPtr, nullptr);
    context->Dispatch(kEnvSize / 8, kEnvSize / 8, 6);
    ClearCsState(context);

    m_currentPath = filePath;
    return BakeIrradianceAndPrefilter(device, context);
}

bool IBLResources::BakeIrradianceAndPrefilter(ID3D11Device* device, ID3D11DeviceContext* context) {
    if (!device || !context || !m_csIrradiance || !m_csPrefilter || !m_envSrv || !m_irradianceTex || !m_prefilterTex) {
        return false;
    }

    ID3D11Buffer*       cbPtr   = m_bakeCB.Get();
    ID3D11SamplerState* sampPtr = m_linearClamp.Get();
    context->CSSetConstantBuffers(0, 1, &cbPtr);
    context->CSSetSamplers(0, 1, &sampPtr);

    // 1. Irradiance Map 生成
    {
        ComPtr<ID3D11UnorderedAccessView> uav;
        if (!CreateCubeUav(device, m_irradianceTex.Get(), 0, uav)) return false;

        BakeCB cb{ kIrradianceSize, 0.0f, {}, {}, 0.0f };
        Dx11Helpers::UpdateConstantBuffer(context, m_bakeCB.Get(), cb);

        ID3D11ShaderResourceView*  srvPtr = m_envSrv.Get();
        ID3D11UnorderedAccessView* uavPtr = uav.Get();
        context->CSSetShader(m_csIrradiance.Get(), nullptr, 0);
        context->CSSetShaderResources(0, 1, &srvPtr);
        context->CSSetUnorderedAccessViews(0, 1, &uavPtr, nullptr);
        context->Dispatch(kIrradianceSize / 8, kIrradianceSize / 8, 6);
        ClearCsState(context);
    }

    // 2. Prefiltered Env Map 生成 (Mip ごと)
    for (UINT mip = 0; mip < kPrefilterMipLevels; ++mip) {
        const UINT mipSize = kEnvSize >> mip;
        ComPtr<ID3D11UnorderedAccessView> uav;
        if (!CreateCubeUav(device, m_prefilterTex.Get(), mip, uav)) return false;

        const float roughness = static_cast<float>(mip) / kMaxPrefilterLod;
        BakeCB cb{ mipSize, roughness, {}, {}, 0.0f };
        Dx11Helpers::UpdateConstantBuffer(context, m_bakeCB.Get(), cb);

        ID3D11ShaderResourceView*  srvPtr = m_envSrv.Get();
        ID3D11UnorderedAccessView* uavPtr = uav.Get();
        context->CSSetShader(m_csPrefilter.Get(), nullptr, 0);
        context->CSSetShaderResources(0, 1, &srvPtr);
        context->CSSetUnorderedAccessViews(0, 1, &uavPtr, nullptr);
        context->Dispatch((mipSize + 7) / 8, (mipSize + 7) / 8, 6);
        ClearCsState(context);
    }

    return true;
}
