#include "ModelLoader.h"
#include "Mesh.h"

#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <assimp/postprocess.h>
#include <assimp/GltfMaterial.h>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include <algorithm>
#include <limits>
#include <unordered_map>
#include <vector>

using namespace DirectX;
using Microsoft::WRL::ComPtr;

namespace {

ComPtr<ID3D11ShaderResourceView> CreateSrvFromRgba(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    const unsigned char* rgba,
    int width,
    int height,
    DXGI_FORMAT format
) {
    if (!device || !context || !rgba || width <= 0 || height <= 0) {
        return nullptr;
    }

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width            = static_cast<UINT>(width);
    desc.Height           = static_cast<UINT>(height);
    desc.MipLevels        = 0;
    desc.ArraySize        = 1;
    desc.Format           = format;
    desc.SampleDesc.Count = 1;
    desc.Usage            = D3D11_USAGE_DEFAULT;
    desc.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    desc.MiscFlags        = D3D11_RESOURCE_MISC_GENERATE_MIPS;

    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(device->CreateTexture2D(&desc, nullptr, &tex))) {
        return nullptr;
    }

    context->UpdateSubresource(tex.Get(), 0, nullptr, rgba, static_cast<UINT>(width * 4), 0);

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format                    = format;
    srvDesc.ViewDimension             = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MostDetailedMip = 0;
    srvDesc.Texture2D.MipLevels       = static_cast<UINT>(-1);

    ComPtr<ID3D11ShaderResourceView> srv;
    if (FAILED(device->CreateShaderResourceView(tex.Get(), &srvDesc, &srv))) {
        return nullptr;
    }

    context->GenerateMips(srv.Get());
    return srv;
}

ComPtr<ID3D11ShaderResourceView> LoadTextureFromAssimp(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    const aiScene* scene,
    const std::filesystem::path& modelDir,
    const aiString& texPath,
    DXGI_FORMAT format,
    std::unordered_map<std::string, ComPtr<ID3D11ShaderResourceView>>& cache
) {
    if (texPath.length == 0) {
        return nullptr;
    }

    const std::string key = std::string(texPath.C_Str()) + "#" + std::to_string(static_cast<int>(format));
    if (auto it = cache.find(key); it != cache.end()) {
        return it->second;
    }

    ComPtr<ID3D11ShaderResourceView> srv;
    const aiTexture* embedded = scene->GetEmbeddedTexture(texPath.C_Str());
    if (embedded) {
        if (embedded->mHeight == 0) {
            int w = 0, h = 0, comp = 0;
            unsigned char* pixels = stbi_load_from_memory(
                reinterpret_cast<const unsigned char*>(embedded->pcData),
                static_cast<int>(embedded->mWidth),
                &w, &h, &comp, 4
            );
            if (pixels) {
                srv = CreateSrvFromRgba(device, context, pixels, w, h, format);
                stbi_image_free(pixels);
            }
        } else {
            const int w = static_cast<int>(embedded->mWidth);
            const int h = static_cast<int>(embedded->mHeight);
            std::vector<unsigned char> rgba(static_cast<size_t>(w) * h * 4);
            for (int i = 0; i < w * h; ++i) {
                rgba[i * 4 + 0] = embedded->pcData[i].r;
                rgba[i * 4 + 1] = embedded->pcData[i].g;
                rgba[i * 4 + 2] = embedded->pcData[i].b;
                rgba[i * 4 + 3] = embedded->pcData[i].a;
            }
            srv = CreateSrvFromRgba(device, context, rgba.data(), w, h, format);
        }
    } else {
        const std::filesystem::path relPath(reinterpret_cast<const char8_t*>(texPath.C_Str()));
        std::filesystem::path fullPath = modelDir / relPath;
        if (!std::filesystem::exists(fullPath)) {
            fullPath = modelDir / relPath.filename();
        }
        if (std::filesystem::exists(fullPath)) {
            const std::u8string u8Full = fullPath.u8string();
            int w = 0, h = 0, comp = 0;
            unsigned char* pixels = stbi_load(reinterpret_cast<const char*>(u8Full.c_str()), &w, &h, &comp, 4);
            if (pixels) {
                srv = CreateSrvFromRgba(device, context, pixels, w, h, format);
                stbi_image_free(pixels);
            }
        }
    }

    cache[key] = srv;
    return srv;
}

} // namespace

bool ModelLoader::Load(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    const std::filesystem::path& filePath,
    Mesh& outMesh,
    std::string& outError
) {
    if (!device || !context) {
        outError = "Invalid D3D11 device/context.";
        return false;
    }

    const std::u8string u8Path  = filePath.u8string();
    const char*         pathStr = reinterpret_cast<const char*>(u8Path.c_str());

    Assimp::Importer importer;
    const unsigned int flags =
        aiProcess_Triangulate |
        aiProcess_GenSmoothNormals |
        aiProcess_CalcTangentSpace |
        aiProcess_ConvertToLeftHanded |
        aiProcess_PreTransformVertices |
        aiProcess_JoinIdenticalVertices;

    const aiScene* scene = importer.ReadFile(pathStr, flags);
    if (!scene || !scene->mRootNode || (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE) != 0 || scene->mNumMeshes == 0) {
        outError = importer.GetErrorString();
        if (outError.empty()) {
            outError = "Failed to load model or model has no meshes.";
        }
        return false;
    }

    // マテリアル & テクスチャ読込
    const std::filesystem::path modelDir = filePath.parent_path();
    std::unordered_map<std::string, ComPtr<ID3D11ShaderResourceView>> texCache;
    std::vector<ModelMaterial> materials(scene->mNumMaterials);

    for (unsigned int m = 0; m < scene->mNumMaterials; ++m) {
        const aiMaterial* aiMat = scene->mMaterials[m];
        ModelMaterial&    mat   = materials[m];

        aiColor4D baseCol(1.0f, 1.0f, 1.0f, 1.0f);
        if (aiMat->Get(AI_MATKEY_BASE_COLOR, baseCol) == AI_SUCCESS ||
            aiMat->Get(AI_MATKEY_COLOR_DIFFUSE, baseCol) == AI_SUCCESS) {
            mat.baseColor = { baseCol.r, baseCol.g, baseCol.b };
        }

        float metallic = 1.0f;
        if (aiMat->Get(AI_MATKEY_METALLIC_FACTOR, metallic) == AI_SUCCESS) {
            mat.metallicFactor = metallic;
        }
        float roughness = 1.0f;
        if (aiMat->Get(AI_MATKEY_ROUGHNESS_FACTOR, roughness) == AI_SUCCESS) {
            mat.roughnessFactor = roughness;
        }

        aiString texPath;
        if (aiMat->GetTexture(AI_MATKEY_BASE_COLOR_TEXTURE, &texPath) == AI_SUCCESS ||
            aiMat->GetTexture(aiTextureType_DIFFUSE, 0, &texPath) == AI_SUCCESS) {
            mat.albedoSrv = LoadTextureFromAssimp(device, context, scene, modelDir, texPath, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, texCache);
        }

        texPath.Clear();
        if (aiMat->GetTexture(aiTextureType_NORMALS, 0, &texPath) == AI_SUCCESS ||
            aiMat->GetTexture(aiTextureType_HEIGHT, 0, &texPath) == AI_SUCCESS) {
            mat.normalSrv = LoadTextureFromAssimp(device, context, scene, modelDir, texPath, DXGI_FORMAT_R8G8B8A8_UNORM, texCache);
        }

        texPath.Clear();
        if (aiMat->GetTexture(AI_MATKEY_GLTF_PBRMETALLICROUGHNESS_METALLICROUGHNESS_TEXTURE, &texPath) == AI_SUCCESS ||
            aiMat->GetTexture(aiTextureType_METALNESS, 0, &texPath) == AI_SUCCESS ||
            aiMat->GetTexture(aiTextureType_DIFFUSE_ROUGHNESS, 0, &texPath) == AI_SUCCESS) {
            mat.metallicRoughnessSrv = LoadTextureFromAssimp(device, context, scene, modelDir, texPath, DXGI_FORMAT_R8G8B8A8_UNORM, texCache);
        }
    }

    std::vector<Vertex>  vertices;
    std::vector<UINT>    indices;
    std::vector<SubMesh> subMeshes;

    XMFLOAT3 minPos{
        (std::numeric_limits<float>::max)(),
        (std::numeric_limits<float>::max)(),
        (std::numeric_limits<float>::max)()
    };
    XMFLOAT3 maxPos{
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest()
    };

    for (unsigned int m = 0; m < scene->mNumMeshes; ++m) {
        const aiMesh* aiM = scene->mMeshes[m];
        if (!aiM || !aiM->HasPositions()) {
            continue;
        }

        const UINT baseVertex = static_cast<UINT>(vertices.size());
        const UINT startIndex = static_cast<UINT>(indices.size());
        vertices.reserve(vertices.size() + aiM->mNumVertices);

        for (unsigned int i = 0; i < aiM->mNumVertices; ++i) {
            Vertex v{};
            v.position = { aiM->mVertices[i].x, aiM->mVertices[i].y, aiM->mVertices[i].z };

            if (aiM->HasNormals()) {
                v.normal = { aiM->mNormals[i].x, aiM->mNormals[i].y, aiM->mNormals[i].z };
            } else {
                v.normal = { 0.0f, 1.0f, 0.0f };
            }

            if (aiM->HasTextureCoords(0)) {
                v.uv = { aiM->mTextureCoords[0][i].x, aiM->mTextureCoords[0][i].y };
            } else {
                v.uv = { 0.0f, 0.0f };
            }

            if (aiM->HasTangentsAndBitangents()) {
                const XMVECTOR nVec = XMVectorSet(v.normal.x, v.normal.y, v.normal.z, 0.0f);
                const XMVECTOR tVec = XMVectorSet(aiM->mTangents[i].x, aiM->mTangents[i].y, aiM->mTangents[i].z, 0.0f);
                const XMVECTOR bVec = XMVectorSet(aiM->mBitangents[i].x, aiM->mBitangents[i].y, aiM->mBitangents[i].z, 0.0f);
                const float handedness = (XMVectorGetX(XMVector3Dot(XMVector3Cross(nVec, tVec), bVec)) < 0.0f) ? -1.0f : 1.0f;
                v.tangent = { aiM->mTangents[i].x, aiM->mTangents[i].y, aiM->mTangents[i].z, handedness };
            } else {
                v.tangent = { 1.0f, 0.0f, 0.0f, 1.0f };
            }

            minPos.x = (std::min)(minPos.x, v.position.x);
            minPos.y = (std::min)(minPos.y, v.position.y);
            minPos.z = (std::min)(minPos.z, v.position.z);
            maxPos.x = (std::max)(maxPos.x, v.position.x);
            maxPos.y = (std::max)(maxPos.y, v.position.y);
            maxPos.z = (std::max)(maxPos.z, v.position.z);

            vertices.push_back(v);
        }

        for (unsigned int f = 0; f < aiM->mNumFaces; ++f) {
            const aiFace& face = aiM->mFaces[f];
            if (face.mNumIndices != 3) {
                continue;
            }
            indices.push_back(baseVertex + face.mIndices[0]);
            indices.push_back(baseVertex + face.mIndices[1]);
            indices.push_back(baseVertex + face.mIndices[2]);
        }

        const UINT indexCount = static_cast<UINT>(indices.size()) - startIndex;
        if (indexCount > 0) {
            subMeshes.push_back({ startIndex, indexCount, aiM->mMaterialIndex });
        }
    }

    if (vertices.empty() || indices.empty()) {
        outError = "Model contains no valid triangle geometry.";
        return false;
    }

    // AABB 正規化: 最大辺を 1.8m にスケーリングし、XZ 中心=0 / 底面 Y=0 に接地させる
    const float sizeX     = maxPos.x - minPos.x;
    const float sizeY     = maxPos.y - minPos.y;
    const float sizeZ     = maxPos.z - minPos.z;
    const float maxExtent = (std::max)({ sizeX, sizeY, sizeZ, 1e-4f });
    const float scale     = 1.8f / maxExtent;

    const float centerX = (minPos.x + maxPos.x) * 0.5f;
    const float centerZ = (minPos.z + maxPos.z) * 0.5f;
    const float bottomY = minPos.y;

    for (auto& v : vertices) {
        v.position.x = (v.position.x - centerX) * scale;
        v.position.y = (v.position.y - bottomY) * scale;
        v.position.z = (v.position.z - centerZ) * scale;
    }

    Mesh loaded = Mesh::CreateFromData(device, vertices, indices, std::move(subMeshes), std::move(materials));
    if (!loaded.IsValid()) {
        outError = "Failed to create GPU buffers for loaded model.";
        return false;
    }

    outMesh = std::move(loaded);
    outError.clear();
    return true;
}
