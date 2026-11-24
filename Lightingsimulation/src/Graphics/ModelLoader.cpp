#include "ModelLoader.h"
#include "Material.h"
#include "../Scene/Scene.h"

#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <assimp/postprocess.h>
#include <assimp/config.h>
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
        desc.Width = static_cast<UINT>(width);
        desc.Height = static_cast<UINT>(height);
        desc.MipLevels = 0;
        desc.ArraySize = 1;
        desc.Format = format;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;

        ComPtr<ID3D11Texture2D> tex;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, &tex))) {
            return nullptr;
        }

        context->UpdateSubresource(tex.Get(), 0, nullptr, rgba, static_cast<UINT>(width * 4), 0);

        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = format;
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MostDetailedMip = 0;
        srvDesc.Texture2D.MipLevels = static_cast<UINT>(-1);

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
        std::unordered_map<std::string, ComPtr<ID3D11ShaderResourceView>>& cache,
        std::string* outDebug = nullptr
    ) {
        if (texPath.length == 0) {
            if (outDebug) *outDebug = "(empty path)";
            return nullptr;
        }

        const std::string key = std::string(texPath.C_Str()) + "#" + std::to_string(static_cast<int>(format));
        if (auto it = cache.find(key); it != cache.end()) {
            if (outDebug) *outDebug = std::string(texPath.C_Str()) + (it->second ? " [OK]" : " [FAIL]");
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
            }
            else {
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
            if (outDebug) *outDebug = std::string(texPath.C_Str()) + (srv ? " [Embedded OK]" : " [Embedded FAIL]");
        }
        else {
            const std::filesystem::path relPath(reinterpret_cast<const char8_t*>(texPath.C_Str()));
            const std::filesystem::path fileName = relPath.filename();
            const std::filesystem::path parentDir = modelDir.parent_path();
            const std::filesystem::path candidates[] = {
                modelDir / relPath,
                modelDir / fileName,
                modelDir / "textures" / fileName,
                modelDir / "Textures" / fileName,
                parentDir / fileName,
                parentDir / "textures" / fileName,
                parentDir / "Textures" / fileName,
            };
            std::filesystem::path fullPath;
            for (const auto& c : candidates) {
                std::error_code ec;
                if (std::filesystem::exists(c, ec)) {
                    fullPath = c;
                    break;
                }
            }
            if (!fullPath.empty()) {
                const std::u8string u8Full = fullPath.u8string();
                int w = 0, h = 0, comp = 0;
                unsigned char* pixels = stbi_load(reinterpret_cast<const char*>(u8Full.c_str()), &w, &h, &comp, 4);
                if (pixels) {
                    srv = CreateSrvFromRgba(device, context, pixels, w, h, format);
                    stbi_image_free(pixels);
                }
                if (outDebug) *outDebug = std::string(texPath.C_Str()) + (srv ? " [OK]" : " [Decode FAIL]");
            }
            else {
                if (outDebug) *outDebug = std::string(texPath.C_Str()) + " [Not Found]";
            }
        }

        cache[key] = srv;
        return srv;
    }

    /// Assimp の列ベクトル規約行列 (aiMatrix4x4) を転置して DirectXMath 行ベクトル規約へ変換する。
    XMMATRIX AiMatrixToXM(const aiMatrix4x4& m) {
        return XMMatrixTranspose(XMMATRIX(
            m.a1, m.a2, m.a3, m.a4,
            m.b1, m.b2, m.b3, m.b4,
            m.c1, m.c2, m.c3, m.c4,
            m.d1, m.d2, m.d3, m.d4
        ));
    }

    ModelNodeInfo ExtractNodeInfo(const aiNode* node) {
        ModelNodeInfo info{};
        if (!node) {
            return info;
        }
        info.name = (node->mName.length > 0) ? node->mName.C_Str() : "Node";
        XMStoreFloat4x4(&info.localTransform, AiMatrixToXM(node->mTransformation));
        info.meshIndices.reserve(node->mNumMeshes);
        for (unsigned int i = 0; i < node->mNumMeshes; ++i) {
            info.meshIndices.push_back(node->mMeshes[i]);
        }
        info.children.reserve(node->mNumChildren);
        for (unsigned int c = 0; c < node->mNumChildren; ++c) {
            info.children.push_back(ExtractNodeInfo(node->mChildren[c]));
        }
        return info;
    }

    void BuildNodeRecursive(
        const ModelNodeInfo& node,
        const XMMATRIX& parentModelMat,
        Scene& scene,
        EntityId parentEntity,
        EntityId rootAnimatorEntity,
        const std::shared_ptr<ModelAsset>& asset,
        XMFLOAT3& globalMin,
        XMFLOAT3& globalMax,
        bool& hasBounds
    ) {
        const std::string& nodeName = node.name.empty() ? std::string("Node") : node.name;
        const EntityId     entityId = scene.CreateEntity(nodeName);
        scene.SetParent(entityId, parentEntity);

        const XMMATRIX localMat = XMLoadFloat4x4(&node.localTransform);
        XMVECTOR sVec{}, rVec{}, tVec{};
        if (XMMatrixDecompose(&sVec, &rVec, &tVec, localMat)) {
            XMFLOAT3 pos{}, scl{};
            XMFLOAT4 quat{};
            XMStoreFloat3(&pos, tVec);
            XMStoreFloat4(&quat, rVec);
            XMStoreFloat3(&scl, sVec);
            scene.SetPosition(entityId, pos);
            scene.SetRotationQuat(entityId, quat);
            scene.SetScale(entityId, scl);
        }

        const XMMATRIX modelMat = localMat * parentModelMat;

        auto expandBoundsWithMesh = [&](unsigned int meshIdx) {
            if (!asset || meshIdx >= asset->meshBounds.size() || !asset->meshBounds[meshIdx].valid) {
                return;
            }
            const XMFLOAT3& bMin = asset->meshBounds[meshIdx].minPos;
            const XMFLOAT3& bMax = asset->meshBounds[meshIdx].maxPos;
            const XMFLOAT3  corners[8] = {
                { bMin.x, bMin.y, bMin.z },{ bMax.x, bMin.y, bMin.z },
                { bMin.x, bMax.y, bMin.z },{ bMax.x, bMax.y, bMin.z },
                { bMin.x, bMin.y, bMax.z },{ bMax.x, bMin.y, bMax.z },
                { bMin.x, bMax.y, bMax.z },{ bMax.x, bMax.y, bMax.z },
            };
            for (const auto& c : corners) {
                XMFLOAT3 wc{};
                XMStoreFloat3(&wc, XMVector3TransformCoord(XMLoadFloat3(&c), modelMat));
                if (!hasBounds) {
                    globalMin = wc;
                    globalMax = wc;
                    hasBounds = true;
                }
                else {
                    globalMin.x = (std::min)(globalMin.x, wc.x);
                    globalMin.y = (std::min)(globalMin.y, wc.y);
                    globalMin.z = (std::min)(globalMin.z, wc.z);
                    globalMax.x = (std::max)(globalMax.x, wc.x);
                    globalMax.y = (std::max)(globalMax.y, wc.y);
                    globalMax.z = (std::max)(globalMax.z, wc.z);
                }
            }
        };

        auto attachRenderer = [&](EntityId targetId, unsigned int meshIdx) {
            if (!asset || meshIdx >= asset->meshes.size() || !asset->meshes[meshIdx].IsValid()) {
                return;
            }
            MeshRendererComponent mr{};
            mr.mesh           = &asset->meshes[meshIdx];
            mr.meshSource     = MeshSourceType::ModelMesh;
            mr.modelGuid      = asset->guid;
            mr.modelMeshIndex = static_cast<int32_t>(meshIdx);
            mr.modelAsset     = asset;
            if (mr.mesh->IsSkinned() && asset->HasAnimations()) {
                mr.animatorEntity = rootAnimatorEntity;
            }
            for (const auto& srcMat : mr.mesh->GetMaterials()) {
                mr.materials.push_back(Material::FromModelMaterial(srcMat));
            }
            mr.albedo = { 1.0f, 1.0f, 1.0f };
            mr.metallic = 1.0f;
            mr.roughness = 1.0f;
            mr.materialId = 1;
            mr.lightingId = 1;
            mr.outlineMask = 1;
            mr.useTextures = true;
            scene.AddMeshRenderer(targetId, mr);
            expandBoundsWithMesh(meshIdx);
        };

        if (node.meshIndices.size() == 1) {
            attachRenderer(entityId, node.meshIndices[0]);
        } else if (node.meshIndices.size() > 1) {
            for (size_t i = 0; i < node.meshIndices.size(); ++i) {
                const EntityId partId = scene.CreateEntity(nodeName + "_part" + std::to_string(i));
                scene.SetParent(partId, entityId);
                attachRenderer(partId, node.meshIndices[i]);
            }
        }

        for (const auto& child : node.children) {
            BuildNodeRecursive(child, modelMat, scene, entityId, rootAnimatorEntity, asset, globalMin, globalMax, hasBounds);
        }
    }

    void ExtractAnimationClips(
        const aiScene* aiScn,
        const std::filesystem::path& filePath,
        std::vector<AnimationClip>& outClips
    ) {
        if (!aiScn) {
            return;
        }
        const std::u8string u8Stem = filePath.stem().u8string();
        const std::string   stem(reinterpret_cast<const char*>(u8Stem.data()), u8Stem.size());

        for (unsigned int a = 0; a < aiScn->mNumAnimations; ++a) {
            const aiAnimation* aiAnim = aiScn->mAnimations[a];
            if (!aiAnim) {
                continue;
            }
            AnimationClip clip{};
            const std::string rawName = (aiAnim->mName.length > 0) ? aiAnim->mName.C_Str() : ("Clip_" + std::to_string(a));
            clip.name           = stem.empty() ? rawName : (stem + " (" + rawName + ")");
            clip.duration       = static_cast<float>(aiAnim->mDuration);
            clip.ticksPerSecond = (aiAnim->mTicksPerSecond > 1e-4) ? static_cast<float>(aiAnim->mTicksPerSecond) : 25.0f;

            for (unsigned int c = 0; c < aiAnim->mNumChannels; ++c) {
                const aiNodeAnim* aiCh = aiScn->mAnimations[a]->mChannels[c];
                if (!aiCh) {
                    continue;
                }
                AnimationChannel ch{};
                ch.nodeName = aiCh->mNodeName.C_Str();
                ch.positionKeys.reserve(aiCh->mNumPositionKeys);
                for (unsigned int k = 0; k < aiCh->mNumPositionKeys; ++k) {
                    const auto& pk = aiCh->mPositionKeys[k];
                    ch.positionKeys.push_back({ static_cast<float>(pk.mTime), { pk.mValue.x, pk.mValue.y, pk.mValue.z } });
                }
                ch.rotationKeys.reserve(aiCh->mNumRotationKeys);
                for (unsigned int k = 0; k < aiCh->mNumRotationKeys; ++k) {
                    const auto& rk = aiCh->mRotationKeys[k];
                    ch.rotationKeys.push_back({ static_cast<float>(rk.mTime), { rk.mValue.x, rk.mValue.y, rk.mValue.z, rk.mValue.w } });
                }
                ch.scaleKeys.reserve(aiCh->mNumScalingKeys);
                for (unsigned int k = 0; k < aiCh->mNumScalingKeys; ++k) {
                    const auto& sk = aiCh->mScalingKeys[k];
                    ch.scaleKeys.push_back({ static_cast<float>(sk.mTime), { sk.mValue.x, sk.mValue.y, sk.mValue.z } });
                }
                clip.channels[ch.nodeName] = std::move(ch);
            }
            outClips.push_back(std::move(clip));
        }
    }

} // namespace

bool ModelLoader::LoadAssetOnly(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    const std::filesystem::path& filePath,
    std::shared_ptr<ModelAsset>& outAsset,
    std::string& outError
) {
    if (!device || !context) {
        outError = "Invalid D3D11 device/context.";
        return false;
    }

    const std::u8string u8Path = filePath.u8string();
    const char* pathStr = reinterpret_cast<const char*>(u8Path.c_str());

    Assimp::Importer importer;
    importer.SetPropertyBool(AI_CONFIG_IMPORT_FBX_PRESERVE_PIVOTS, false);
    // 階層展開のため aiProcess_PreTransformVertices は使わない
    const unsigned int flags =
        aiProcess_Triangulate |
        aiProcess_GenSmoothNormals |
        aiProcess_CalcTangentSpace |
        aiProcess_ConvertToLeftHanded |
        aiProcess_JoinIdenticalVertices;

    const aiScene* aiScn = importer.ReadFile(pathStr, flags);
    if (!aiScn || !aiScn->mRootNode || (aiScn->mFlags & AI_SCENE_FLAGS_INCOMPLETE) != 0 || aiScn->mNumMeshes == 0) {
        outError = importer.GetErrorString();
        if (outError.empty()) {
            outError = "Failed to load model or model has no meshes.";
        }
        return false;
    }

    // マテリアル & テクスチャ読込
    const std::filesystem::path modelDir = filePath.parent_path();
    std::unordered_map<std::string, ComPtr<ID3D11ShaderResourceView>> texCache;
    std::vector<ModelMaterial> materials(aiScn->mNumMaterials);

    for (unsigned int m = 0; m < aiScn->mNumMaterials; ++m) {
        const aiMaterial* aiMat = aiScn->mMaterials[m];
        ModelMaterial& mat = materials[m];

        aiString matName;
        if (aiMat->Get(AI_MATKEY_NAME, matName) == AI_SUCCESS && matName.length > 0) {
            mat.name = matName.C_Str();
        }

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

        aiUVTransform uvTransform{};
        if (aiMat->Get(AI_MATKEY_UVTRANSFORM(aiTextureType_BASE_COLOR, 0), uvTransform) == AI_SUCCESS ||
            aiMat->Get(AI_MATKEY_UVTRANSFORM(aiTextureType_DIFFUSE, 0), uvTransform) == AI_SUCCESS) {
            if (std::abs(uvTransform.mScaling.x) > 1e-5f) mat.uvScale.x = uvTransform.mScaling.x;
            if (std::abs(uvTransform.mScaling.y) > 1e-5f) mat.uvScale.y = uvTransform.mScaling.y;
            mat.uvOffset = { uvTransform.mTranslation.x, uvTransform.mTranslation.y };
        }

        int uvSrc = 0;
        if (aiMat->Get(AI_MATKEY_UVWSRC(aiTextureType_BASE_COLOR, 0), uvSrc) == AI_SUCCESS ||
            aiMat->Get(AI_MATKEY_UVWSRC(aiTextureType_DIFFUSE, 0), uvSrc) == AI_SUCCESS) {
            mat.uvChannel = (uvSrc >= 0) ? uvSrc : 0;
        }

        aiString texPath;
        if ((aiMat->GetTexture(AI_MATKEY_BASE_COLOR_TEXTURE, &texPath) == AI_SUCCESS && texPath.length > 0) ||
            (aiMat->GetTexture(aiTextureType_DIFFUSE, 0, &texPath) == AI_SUCCESS && texPath.length > 0)) {
            mat.albedoSrv = LoadTextureFromAssimp(device, context, aiScn, modelDir, texPath, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, texCache, &mat.albedoDebug);
        }
        else {
            mat.albedoDebug = "(none in FBX)";
        }

        texPath.Clear();
        if ((aiMat->GetTexture(aiTextureType_NORMALS, 0, &texPath) == AI_SUCCESS && texPath.length > 0) ||
            (aiMat->GetTexture(aiTextureType_HEIGHT, 0, &texPath) == AI_SUCCESS && texPath.length > 0)) {
            mat.normalSrv = LoadTextureFromAssimp(device, context, aiScn, modelDir, texPath, DXGI_FORMAT_R8G8B8A8_UNORM, texCache);
        }

        texPath.Clear();
        if ((aiMat->GetTexture(AI_MATKEY_GLTF_PBRMETALLICROUGHNESS_METALLICROUGHNESS_TEXTURE, &texPath) == AI_SUCCESS && texPath.length > 0) ||
            (aiMat->GetTexture(aiTextureType_METALNESS, 0, &texPath) == AI_SUCCESS && texPath.length > 0) ||
            (aiMat->GetTexture(aiTextureType_DIFFUSE_ROUGHNESS, 0, &texPath) == AI_SUCCESS && texPath.length > 0)) {
            mat.metallicRoughnessSrv = LoadTextureFromAssimp(device, context, aiScn, modelDir, texPath, DXGI_FORMAT_R8G8B8A8_UNORM, texCache);
        }
    }

    // aiMesh ごとに個別 Mesh を生成
    ModelAsset newAsset;
    newAsset.sourcePath = filePath;
    newAsset.meshes.resize(aiScn->mNumMeshes);
    newAsset.meshBounds.resize(aiScn->mNumMeshes);
    newAsset.skeleton = std::make_shared<SkeletonData>();
    XMStoreFloat4x4(
        &newAsset.skeleton->globalInverseTransform,
        XMMatrixInverse(nullptr, AiMatrixToXM(aiScn->mRootNode->mTransformation))
    );
    auto& meshBounds = newAsset.meshBounds;

    for (unsigned int m = 0; m < aiScn->mNumMeshes; ++m) {
        const aiMesh* aiM = aiScn->mMeshes[m];
        if (!aiM || !aiM->HasPositions()) {
            continue;
        }

        std::vector<Vertex> vertices;
        std::vector<UINT>   indices;
        vertices.reserve(aiM->mNumVertices);

        MeshLocalBounds bounds{};
        bounds.minPos = { (std::numeric_limits<float>::max)(), (std::numeric_limits<float>::max)(), (std::numeric_limits<float>::max)() };
        bounds.maxPos = { std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest() };

        unsigned int useUvCh = 0;
        if (aiM->mMaterialIndex < materials.size()) {
            useUvCh = static_cast<unsigned int>(materials[aiM->mMaterialIndex].uvChannel);
        }
        if (!aiM->HasTextureCoords(useUvCh)) {
            useUvCh = 0;
        }
        XMFLOAT2 uvMin{ (std::numeric_limits<float>::max)(), (std::numeric_limits<float>::max)() };
        XMFLOAT2 uvMax{ std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest() };

        for (unsigned int i = 0; i < aiM->mNumVertices; ++i) {
            Vertex v{};
            v.position = { aiM->mVertices[i].x, aiM->mVertices[i].y, aiM->mVertices[i].z };
            v.normal = aiM->HasNormals() ? XMFLOAT3(aiM->mNormals[i].x, aiM->mNormals[i].y, aiM->mNormals[i].z) : XMFLOAT3(0.0f, 1.0f, 0.0f);
            v.uv = aiM->HasTextureCoords(useUvCh) ? XMFLOAT2(aiM->mTextureCoords[useUvCh][i].x, aiM->mTextureCoords[useUvCh][i].y) : XMFLOAT2(0.0f, 0.0f);
            uvMin.x = (std::min)(uvMin.x, v.uv.x);
            uvMin.y = (std::min)(uvMin.y, v.uv.y);
            uvMax.x = (std::max)(uvMax.x, v.uv.x);
            uvMax.y = (std::max)(uvMax.y, v.uv.y);

            if (aiM->HasTangentsAndBitangents()) {
                const XMVECTOR nVec = XMVectorSet(v.normal.x, v.normal.y, v.normal.z, 0.0f);
                const XMVECTOR tVec = XMVectorSet(aiM->mTangents[i].x, aiM->mTangents[i].y, aiM->mTangents[i].z, 0.0f);
                const XMVECTOR bVec = XMVectorSet(aiM->mBitangents[i].x, aiM->mBitangents[i].y, aiM->mBitangents[i].z, 0.0f);
                const float handedness = (XMVectorGetX(XMVector3Dot(XMVector3Cross(nVec, tVec), bVec)) < 0.0f) ? -1.0f : 1.0f;
                v.tangent = { aiM->mTangents[i].x, aiM->mTangents[i].y, aiM->mTangents[i].z, handedness };
            }
            else {
                v.tangent = { 1.0f, 0.0f, 0.0f, 1.0f };
            }

            bounds.minPos.x = (std::min)(bounds.minPos.x, v.position.x);
            bounds.minPos.y = (std::min)(bounds.minPos.y, v.position.y);
            bounds.minPos.z = (std::min)(bounds.minPos.z, v.position.z);
            bounds.maxPos.x = (std::max)(bounds.maxPos.x, v.position.x);
            bounds.maxPos.y = (std::max)(bounds.maxPos.y, v.position.y);
            bounds.maxPos.z = (std::max)(bounds.maxPos.z, v.position.z);
            bounds.valid = true;
            vertices.push_back(v);
        }

        for (unsigned int f = 0; f < aiM->mNumFaces; ++f) {
            const aiFace& face = aiM->mFaces[f];
            if (face.mNumIndices == 3) {
                indices.push_back(face.mIndices[0]);
                indices.push_back(face.mIndices[1]);
                indices.push_back(face.mIndices[2]);
            }
        }

        if (!vertices.empty() && !indices.empty()) {
            // ボーンウェイト抽出（最大 4 ボーン / 頂点）
            bool meshSkinned = false;
            if (aiM->HasBones()) {
                meshSkinned = true;
                auto& skel = *newAsset.skeleton;
                for (unsigned int b = 0; b < aiM->mNumBones; ++b) {
                    const aiBone* aiB = aiM->mBones[b];
                    const std::string boneName = aiB->mName.C_Str();
                    uint32_t boneIdx = 0;
                    if (auto it = skel.boneNameToIndex.find(boneName); it != skel.boneNameToIndex.end()) {
                        boneIdx = it->second;
                    } else {
                        boneIdx = static_cast<uint32_t>(skel.bones.size());
                        if (boneIdx >= kMaxBones) {
                            continue;
                        }
                        BoneInfo bi{};
                        bi.name = boneName;
                        XMStoreFloat4x4(&bi.offsetMatrix, AiMatrixToXM(aiB->mOffsetMatrix));
                        skel.boneNameToIndex[boneName] = boneIdx;
                        skel.bones.push_back(std::move(bi));
                    }

                    for (unsigned int w = 0; w < aiB->mNumWeights; ++w) {
                        const unsigned int vId = aiB->mWeights[w].mVertexId;
                        const float weight     = aiB->mWeights[w].mWeight;
                        if (vId >= vertices.size() || weight <= 0.0f) {
                            continue;
                        }
                        Vertex& vert = vertices[vId];
                        int minSlot = 0;
                        bool placed = false;
                        for (int s = 0; s < 4; ++s) {
                            if (vert.boneWeights[s] == 0.0f) {
                                vert.boneIndices[s] = boneIdx;
                                vert.boneWeights[s] = weight;
                                placed = true;
                                break;
                            }
                            if (vert.boneWeights[s] < vert.boneWeights[minSlot]) {
                                minSlot = s;
                            }
                        }
                        if (!placed && weight > vert.boneWeights[minSlot]) {
                            vert.boneIndices[minSlot] = boneIdx;
                            vert.boneWeights[minSlot] = weight;
                        }
                    }
                }

                for (Vertex& vert : vertices) {
                    const float sum = vert.boneWeights[0] + vert.boneWeights[1] + vert.boneWeights[2] + vert.boneWeights[3];
                    if (sum > 1e-6f) {
                        const float inv = 1.0f / sum;
                        for (int s = 0; s < 4; ++s) {
                            vert.boneWeights[s] *= inv;
                        }
                    }
                }
            }

            std::vector<SubMesh>       subs{ { 0, static_cast<UINT>(indices.size()), 0 } };
            std::vector<ModelMaterial> mats;
            if (aiM->mMaterialIndex < materials.size()) {
                ModelMaterial matCopy = materials[aiM->mMaterialIndex];
                matCopy.uvSetCount = aiM->GetNumUVChannels();
                matCopy.uvMin = uvMin;
                matCopy.uvMax = uvMax;
                mats.push_back(std::move(matCopy));
            }
            newAsset.meshes[m] = Mesh::CreateFromData(device, vertices, indices, std::move(subs), std::move(mats));
            newAsset.meshes[m].SetSkinned(meshSkinned);
            meshBounds[m] = bounds;
        }
    }

    // アニメーションクリップ抽出
    ExtractAnimationClips(aiScn, filePath, newAsset.animations);

    newAsset.rootNode = ExtractNodeInfo(aiScn->mRootNode);
    outAsset = std::make_shared<ModelAsset>(std::move(newAsset));
    outError.clear();
    return true;
}

bool ModelLoader::InstantiateAsset(
    const std::shared_ptr<ModelAsset>& asset,
    Scene& scene,
    EntityId& outRootEntity
) {
    if (!asset || !asset->IsValid()) {
        return false;
    }

    const std::u8string u8Name = asset->sourcePath.filename().u8string();
    const std::string   rootName = u8Name.empty()
        ? std::string("Model")
        : std::string(reinterpret_cast<const char*>(u8Name.c_str()));
    outRootEntity = scene.CreateEntity(rootName);

    XMFLOAT3 globalMin{}, globalMax{};
    bool     hasBounds = false;
    BuildNodeRecursive(
        asset->rootNode,
        XMMatrixIdentity(),
        scene,
        outRootEntity,
        outRootEntity,
        asset,
        globalMin,
        globalMax,
        hasBounds
    );

    if (asset->HasAnimations()) {
        AnimatorComponent anim{};
        anim.modelAsset = asset;
        asset->skeleton->EvaluatePose(&asset->animations[0], 0.0f, true, asset->rootNode, anim.boneMatrices);
        scene.AddAnimator(outRootEntity, std::move(anim));
    }

    if (hasBounds) {
        const float sizeX = globalMax.x - globalMin.x;
        const float sizeY = globalMax.y - globalMin.y;
        const float sizeZ = globalMax.z - globalMin.z;
        const float maxExtent = (std::max)({ sizeX, sizeY, sizeZ, 1e-4f });
        const float scale = 1.8f / maxExtent;

        const float centerX = (globalMin.x + globalMax.x) * 0.5f;
        const float centerZ = (globalMin.z + globalMax.z) * 0.5f;
        const float bottomY = globalMin.y;

        scene.SetScale(outRootEntity, { scale, scale, scale });
        scene.SetPosition(outRootEntity, { -centerX * scale, -bottomY * scale, -centerZ * scale });
    }
    return true;
}

bool ModelLoader::LoadHierarchy(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    const std::filesystem::path& filePath,
    Scene& scene,
    EntityId& outRootEntity,
    std::string& outError
) {
    std::shared_ptr<ModelAsset> asset;
    if (!LoadAssetOnly(device, context, filePath, asset, outError)) {
        return false;
    }
    return InstantiateAsset(asset, scene, outRootEntity);
}

ComPtr<ID3D11ShaderResourceView> ModelLoader::LoadTextureFile(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    const std::filesystem::path& filePath,
    bool srgb
) {
    if (!device || !context || !std::filesystem::exists(filePath)) {
        return nullptr;
    }
    const std::u8string u8Path = filePath.u8string();
    int w = 0, h = 0, comp = 0;
    unsigned char* pixels = stbi_load(reinterpret_cast<const char*>(u8Path.c_str()), &w, &h, &comp, 4);
    if (!pixels) {
        return nullptr;
    }
    const DXGI_FORMAT fmt = srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
    ComPtr<ID3D11ShaderResourceView> srv = CreateSrvFromRgba(device, context, pixels, w, h, fmt);
    stbi_image_free(pixels);
    return srv;
}

bool ModelLoader::LoadAnimationClips(
    const std::filesystem::path& filePath,
    std::vector<AnimationClip>& outClips,
    std::string& outError
) {
    outClips.clear();
    const std::u8string u8Path = filePath.u8string();
    const char* pathStr = reinterpret_cast<const char*>(u8Path.c_str());

    Assimp::Importer importer;
    importer.SetPropertyBool(AI_CONFIG_IMPORT_FBX_PRESERVE_PIVOTS, false);
    const aiScene* aiScn = importer.ReadFile(pathStr, aiProcess_ConvertToLeftHanded);
    if (!aiScn || (aiScn->mFlags & AI_SCENE_FLAGS_INCOMPLETE) != 0 || aiScn->mNumAnimations == 0) {
        outError = importer.GetErrorString();
        if (outError.empty()) {
            outError = "No animation clips found in file.";
        }
        return false;
    }

    ExtractAnimationClips(aiScn, filePath, outClips);
    outError.clear();
    return !outClips.empty();
}
