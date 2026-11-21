#pragma once

#include <d3d11.h>
#include <filesystem>
#include <string>

class Mesh;

/// Assimp を用いて 3D モデル (FBX / glTF / OBJ / COLLADA) と PBR テクスチャを読み込むローダー。
class ModelLoader {
public:
    static bool Load(
        ID3D11Device* device,
        ID3D11DeviceContext* context,
        const std::filesystem::path& filePath,
        Mesh& outMesh,
        std::string& outError
    );
};
