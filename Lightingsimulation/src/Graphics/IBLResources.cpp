#include "IBLResources.h"
#include "Dx11Helpers.h"
#include <d3dcompiler.h>
#include <filesystem>
#include <string>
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
    srvDesc.Format                   = desc.Format;
    srvDesc.ViewDimension            = D3D11_SRV_DIMENSION_TEXTURECUBE;
    srvDesc.TextureCube.MipLevels    = mipLevels;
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

} // namespace

bool IBLResources::Initialize(ID3D11Device* device, ID3D11DeviceContext* context) {
    if (!device || !context) {
        return false;
    }

    const std::filesystem::path shaderPath = ResolveIBLShaderPath();
    ComPtr<ID3D11ComputeShader> csEnv, csIrradiance, csPrefilter, csBrdfLut;
    if (!CompileComputeShader(device, shaderPath, "CSGenerateEnvCube", csEnv) ||
        !CompileComputeShader(device, shaderPath, "CSGenerateIrradiance", csIrradiance) ||
        !CompileComputeShader(device, shaderPath, "CSGeneratePrefilter", csPrefilter) ||
        !CompileComputeShader(device, shaderPath, "CSGenerateBrdfLUT", csBrdfLut)) {
        return false;
    }

    ComPtr<ID3D11Buffer> bakeCB;
    if (!Dx11Helpers::CreateDynamicConstantBuffer<BakeCB>(device, bakeCB)) {
        return false;
    }

    D3D11_SAMPLER_DESC sampDesc{};
    sampDesc.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    ComPtr<ID3D11SamplerState> linearClamp;
    if (FAILED(device->CreateSamplerState(&sampDesc, &linearClamp))) {
        return false;
    }

    constexpr UINT kEnvSize        = 128;
    constexpr UINT kIrradianceSize = 32;
    constexpr UINT kBrdfLutSize    = 128;

    ComPtr<ID3D11Texture2D> envTex, irradianceTex, prefilterTex, brdfLutTex;
    if (!CreateCubeTexture(device, kEnvSize, 1, envTex, m_envSrv) ||
        !CreateCubeTexture(device, kIrradianceSize, 1, irradianceTex, m_irradianceSrv) ||
        !CreateCubeTexture(device, kEnvSize, kPrefilterMipLevels, prefilterTex, m_prefilterSrv)) {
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
    if (FAILED(device->CreateTexture2D(&lutDesc, nullptr, &brdfLutTex)) ||
        FAILED(device->CreateShaderResourceView(brdfLutTex.Get(), nullptr, &m_brdfLutSrv))) {
        return false;
    }
    ComPtr<ID3D11UnorderedAccessView> lutUav;
    if (FAILED(device->CreateUnorderedAccessView(brdfLutTex.Get(), nullptr, &lutUav))) {
        return false;
    }

    auto clearCs = [&]() {
        ID3D11ShaderResourceView*  nullSrv[1] = { nullptr };
        ID3D11UnorderedAccessView* nullUav[2] = { nullptr, nullptr };
        context->CSSetShaderResources(0, 1, nullSrv);
        context->CSSetUnorderedAccessViews(0, 2, nullUav, nullptr);
        context->CSSetShader(nullptr, nullptr, 0);
    };

    ID3D11Buffer*       cbPtr   = bakeCB.Get();
    ID3D11SamplerState* sampPtr = linearClamp.Get();
    context->CSSetConstantBuffers(0, 1, &cbPtr);
    context->CSSetSamplers(0, 1, &sampPtr);

    // 1. 環境マップ生成
    {
        ComPtr<ID3D11UnorderedAccessView> uav;
        if (!CreateCubeUav(device, envTex.Get(), 0, uav)) return false;

        BakeCB cb{ kEnvSize, 0.0f, {}, { 0.577f, -0.577f, 0.577f }, 0.0f };
        Dx11Helpers::UpdateConstantBuffer(context, bakeCB.Get(), cb);

        ID3D11UnorderedAccessView* uavPtr = uav.Get();
        context->CSSetShader(csEnv.Get(), nullptr, 0);
        context->CSSetUnorderedAccessViews(0, 1, &uavPtr, nullptr);
        context->Dispatch(kEnvSize / 8, kEnvSize / 8, 6);
        clearCs();
    }

    // 2. Irradiance Map 生成
    {
        ComPtr<ID3D11UnorderedAccessView> uav;
        if (!CreateCubeUav(device, irradianceTex.Get(), 0, uav)) return false;

        BakeCB cb{ kIrradianceSize, 0.0f, {}, {}, 0.0f };
        Dx11Helpers::UpdateConstantBuffer(context, bakeCB.Get(), cb);

        ID3D11ShaderResourceView*  srvPtr = m_envSrv.Get();
        ID3D11UnorderedAccessView* uavPtr = uav.Get();
        context->CSSetShader(csIrradiance.Get(), nullptr, 0);
        context->CSSetShaderResources(0, 1, &srvPtr);
        context->CSSetUnorderedAccessViews(0, 1, &uavPtr, nullptr);
        context->Dispatch(kIrradianceSize / 8, kIrradianceSize / 8, 6);
        clearCs();
    }

    // 3. Prefiltered Env Map 生成 (Mip ごと)
    for (UINT mip = 0; mip < kPrefilterMipLevels; ++mip) {
        const UINT mipSize = kEnvSize >> mip;
        ComPtr<ID3D11UnorderedAccessView> uav;
        if (!CreateCubeUav(device, prefilterTex.Get(), mip, uav)) return false;

        const float roughness = static_cast<float>(mip) / kMaxPrefilterLod;
        BakeCB cb{ mipSize, roughness, {}, {}, 0.0f };
        Dx11Helpers::UpdateConstantBuffer(context, bakeCB.Get(), cb);

        ID3D11ShaderResourceView*  srvPtr = m_envSrv.Get();
        ID3D11UnorderedAccessView* uavPtr = uav.Get();
        context->CSSetShader(csPrefilter.Get(), nullptr, 0);
        context->CSSetShaderResources(0, 1, &srvPtr);
        context->CSSetUnorderedAccessViews(0, 1, &uavPtr, nullptr);
        context->Dispatch((mipSize + 7) / 8, (mipSize + 7) / 8, 6);
        clearCs();
    }

    // 4. BRDF LUT 生成
    {
        BakeCB cb{ kBrdfLutSize, 0.0f, {}, {}, 0.0f };
        Dx11Helpers::UpdateConstantBuffer(context, bakeCB.Get(), cb);

        ID3D11UnorderedAccessView* uavPtr = lutUav.Get();
        context->CSSetShader(csBrdfLut.Get(), nullptr, 0);
        context->CSSetUnorderedAccessViews(1, 1, &uavPtr, nullptr);
        context->Dispatch(kBrdfLutSize / 8, kBrdfLutSize / 8, 1);
        clearCs();
    }

    return true;
}
