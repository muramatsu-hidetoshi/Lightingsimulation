#include "ShaderHotReload.h"

#pragma comment(lib, "d3dcompiler.lib")

namespace {

std::filesystem::path ResolveShaderPath(const std::filesystem::path& filePath) {
    if (std::filesystem::exists(filePath)) {
        return filePath;
    }
    // exe 直下 (x64/Debug/) から起動された場合のフォールバック
    const std::filesystem::path fallback = std::filesystem::path("../..") / filePath;
    if (std::filesystem::exists(fallback)) {
        return fallback;
    }
    return filePath;
}

} // namespace

bool ShaderHotReload::InitVertexShader(
    ID3D11Device* device,
    const std::filesystem::path& filePath,
    const std::string& entryPoint
) {
    return Init(device, Stage::Vertex, filePath, entryPoint);
}

bool ShaderHotReload::InitPixelShader(
    ID3D11Device* device,
    const std::filesystem::path& filePath,
    const std::string& entryPoint
) {
    return Init(device, Stage::Pixel, filePath, entryPoint);
}

bool ShaderHotReload::InitComputeShader(
    ID3D11Device* device,
    const std::filesystem::path& filePath,
    const std::string& entryPoint
) {
    return Init(device, Stage::Compute, filePath, entryPoint);
}

bool ShaderHotReload::Init(
    ID3D11Device* device,
    Stage stage,
    const std::filesystem::path& filePath,
    const std::string& entryPoint
) {
    m_stage      = stage;
    m_filePath   = ResolveShaderPath(filePath);
    m_entryPoint = entryPoint;
    m_label      = m_filePath.filename().string() + ":" + m_entryPoint;

    std::error_code ec;
    m_lastWriteTime = std::filesystem::last_write_time(m_filePath, ec);
    return CompileAndSwap(device);
}

bool ShaderHotReload::Update(ID3D11Device* device) {
    std::error_code ec;
    if (!std::filesystem::exists(m_filePath, ec)) {
        return false;
    }

    const auto currentWriteTime = std::filesystem::last_write_time(m_filePath, ec);
    if (ec || currentWriteTime == m_lastWriteTime) {
        return false;
    }

    // 保存直後のファイルロック競合を避けるため、タイムスタンプを更新してコンパイルを試行する
    m_lastWriteTime = currentWriteTime;
    return CompileAndSwap(device);
}

bool ShaderHotReload::CompileAndSwap(ID3D11Device* device) {
    if (!device) {
        return false;
    }

    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(_DEBUG)
    flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#endif

    const char* target = "ps_5_0";
    if (m_stage == Stage::Vertex) {
        target = "vs_5_0";
    } else if (m_stage == Stage::Compute) {
        target = "cs_5_0";
    }

    Microsoft::WRL::ComPtr<ID3DBlob> blob;
    Microsoft::WRL::ComPtr<ID3DBlob> errorBlob;
    HRESULT hr = D3DCompileFromFile(
        m_filePath.c_str(),
        nullptr,
        D3D_COMPILE_STANDARD_FILE_INCLUDE,
        m_entryPoint.c_str(),
        target,
        flags,
        0,
        &blob,
        &errorBlob
    );

    if (FAILED(hr)) {
        if (errorBlob) {
            m_lastError.assign(
                static_cast<const char*>(errorBlob->GetBufferPointer()),
                errorBlob->GetBufferSize()
            );
        } else {
            m_lastError = "Failed to compile shader: " + m_filePath.string();
        }
        return false;
    }

    if (m_stage == Stage::Vertex) {
        Microsoft::WRL::ComPtr<ID3D11VertexShader> newVs;
        hr = device->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &newVs);
        if (FAILED(hr)) {
            m_lastError = "CreateVertexShader failed.";
            return false;
        }
        m_vertexShader = newVs;
        m_bytecode     = blob;
    } else if (m_stage == Stage::Pixel) {
        Microsoft::WRL::ComPtr<ID3D11PixelShader> newPs;
        hr = device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &newPs);
        if (FAILED(hr)) {
            m_lastError = "CreatePixelShader failed.";
            return false;
        }
        m_pixelShader = newPs;
        m_bytecode    = blob;
    } else {
        Microsoft::WRL::ComPtr<ID3D11ComputeShader> newCs;
        hr = device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &newCs);
        if (FAILED(hr)) {
            m_lastError = "CreateComputeShader failed.";
            return false;
        }
        m_computeShader = newCs;
        m_bytecode      = blob;
    }

    m_lastError.clear();
    ++m_reloadCount;
    return true;
}
