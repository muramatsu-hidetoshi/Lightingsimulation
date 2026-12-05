#pragma once

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <filesystem>
#include <string>

/// HLSL シェーダーのファイル更新監視とホットリロードを管理するクラス。
/// 仮コンパイル成功時のみシェーダーを差し替え、失敗時は旧シェーダーを維持してエラー文字列を保持する。
class ShaderHotReload {
public:
    bool InitVertexShader(
        ID3D11Device* device,
        const std::filesystem::path& filePath,
        const std::string& entryPoint = "VSMain"
    );

    bool InitPixelShader(
        ID3D11Device* device,
        const std::filesystem::path& filePath,
        const std::string& entryPoint = "PSMain"
    );

    bool InitComputeShader(
        ID3D11Device* device,
        const std::filesystem::path& filePath,
        const std::string& entryPoint = "CSMain"
    );

    /// ファイルの更新日時を確認し、変更されていれば再コンパイルを試みる。
    /// 差し替えが行われた場合 true を返す。
    bool Update(ID3D11Device* device);

    ID3D11VertexShader*  GetVertexShader() const { return m_vertexShader.Get(); }
    ID3D11PixelShader*   GetPixelShader() const { return m_pixelShader.Get(); }
    ID3D11ComputeShader* GetComputeShader() const { return m_computeShader.Get(); }
    ID3DBlob*            GetBytecode() const { return m_bytecode.Get(); }

    bool               HasError() const { return !m_lastError.empty(); }
    const std::string& GetLastError() const { return m_lastError; }
    const std::string& GetLabel() const { return m_label; }
    UINT               GetReloadCount() const { return m_reloadCount; }

private:
    enum class Stage {
        Vertex,
        Pixel,
        Compute,
    };

    bool Init(
        ID3D11Device* device,
        Stage stage,
        const std::filesystem::path& filePath,
        const std::string& entryPoint
    );

    bool CompileAndSwap(ID3D11Device* device);

    Stage                                  m_stage = Stage::Vertex;
    std::filesystem::path                  m_filePath;
    std::string                            m_entryPoint;
    std::string                            m_label;
    std::filesystem::file_time_type        m_lastWriteTime{};
    std::string                            m_lastError;
    UINT                                   m_reloadCount = 0;

    Microsoft::WRL::ComPtr<ID3D11VertexShader>  m_vertexShader;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>   m_pixelShader;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_computeShader;
    Microsoft::WRL::ComPtr<ID3DBlob>            m_bytecode;
};
