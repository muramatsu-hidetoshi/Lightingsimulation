#include "AssetDatabase.h"
#include "JsonUtil.h"
#include "../Graphics/ModelLoader.h"
#include <algorithm>
#include <cctype>

namespace {

std::string ToLowerAscii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

bool IsSubPathOf(const std::filesystem::path& child, const std::filesystem::path& root) {
    std::error_code ec;
    auto cAbs = std::filesystem::weakly_canonical(child, ec);
    auto rAbs = std::filesystem::weakly_canonical(root, ec);
    if (ec) {
        return false;
    }
    auto itR = rAbs.begin();
    auto itC = cAbs.begin();
    for (; itR != rAbs.end(); ++itR, ++itC) {
        if (itC == cAbs.end() || *itR != *itC) {
            return false;
        }
    }
    return true;
}

} // namespace

bool AssetDatabase::Initialize(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    const std::filesystem::path& assetsRoot
) {
    m_device     = device;
    m_context    = context;
    m_assetsRoot = assetsRoot;

    std::error_code ec;
    std::filesystem::create_directories(m_assetsRoot / "Models", ec);
    std::filesystem::create_directories(m_assetsRoot / "Textures", ec);
    std::filesystem::create_directories(m_assetsRoot / "Materials", ec);
    std::filesystem::create_directories(m_assetsRoot / "Scenes", ec);

    Refresh();
    return true;
}

AssetType AssetDatabase::DetectAssetType(const std::filesystem::path& path) {
    const std::string ext = ToLowerAscii(path.extension().string());
    const std::string fn  = ToLowerAscii(path.filename().string());

    if (fn.ends_with(".scene.json")) {
        return AssetType::Scene;
    }
    if (fn.ends_with(".mat.json")) {
        return AssetType::Material;
    }
    if (ext == ".fbx" || ext == ".gltf" || ext == ".glb" || ext == ".obj" || ext == ".dae") {
        return AssetType::Model;
    }
    if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga" || ext == ".bmp" || ext == ".dds") {
        return AssetType::Texture;
    }
    return AssetType::Unknown;
}

const char* AssetDatabase::GetAssetTypeLabel(AssetType type) {
    switch (type) {
    case AssetType::Model:    return "Model";
    case AssetType::Texture:  return "Tex";
    case AssetType::Material: return "Mat";
    case AssetType::Scene:    return "Scene";
    default:                  return "File";
    }
}

bool AssetDatabase::EnsureMetaForFile(const std::filesystem::path& fullPath, AssetRecord& outRecord) {
    const AssetType type = DetectAssetType(fullPath);
    if (type == AssetType::Unknown) {
        return false;
    }

    std::filesystem::path metaPath = fullPath;
    metaPath += ".meta";

    std::string guid;
    nlohmann::json metaJson;
    if (std::filesystem::exists(metaPath) && JsonUtil::LoadFromFile(metaPath, metaJson)) {
        guid = JsonUtil::GetOr<std::string>(metaJson, "guid", "");
    }
    if (guid.empty()) {
        guid = JsonUtil::GenerateGuid();
        nlohmann::json newMeta{
            { "guid", guid },
            { "type", static_cast<uint32_t>(type) }
        };
        JsonUtil::SaveToFile(metaPath, newMeta);
    }

    std::error_code ec;
    const std::filesystem::path rel = std::filesystem::relative(fullPath, m_assetsRoot, ec);
    outRecord.guid         = guid;
    outRecord.type         = type;
    outRecord.relativePath = ec ? fullPath.filename() : rel;
    outRecord.name         = JsonUtil::PathToUtf8(fullPath.filename());
    return true;
}

void AssetDatabase::Refresh() {
    m_records.clear();
    m_guidToIndex.clear();
    m_relPathToIndex.clear();

    std::error_code ec;
    if (!std::filesystem::exists(m_assetsRoot, ec)) {
        return;
    }

    for (const auto& entry : std::filesystem::recursive_directory_iterator(m_assetsRoot, ec)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const auto& p = entry.path();
        if (ToLowerAscii(p.extension().string()) == ".meta") {
            continue;
        }
        AssetRecord rec{};
        if (EnsureMetaForFile(p, rec)) {
            const size_t idx = m_records.size();
            m_guidToIndex[rec.guid] = idx;
            m_relPathToIndex[JsonUtil::PathToUtf8(rec.relativePath)] = idx;
            m_records.push_back(std::move(rec));
        }
    }

    std::sort(m_records.begin(), m_records.end(), [](const AssetRecord& a, const AssetRecord& b) {
        if (a.type != b.type) {
            return static_cast<uint32_t>(a.type) < static_cast<uint32_t>(b.type);
        }
        return a.name < b.name;
    });

    m_guidToIndex.clear();
    m_relPathToIndex.clear();
    for (size_t i = 0; i < m_records.size(); ++i) {
        m_guidToIndex[m_records[i].guid] = i;
        m_relPathToIndex[JsonUtil::PathToUtf8(m_records[i].relativePath)] = i;
    }
}

bool AssetDatabase::ImportFile(
    const std::filesystem::path& sourcePath,
    AssetRecord& outRecord,
    AssetType hintType
) {
    if (!std::filesystem::exists(sourcePath)) {
        return false;
    }

    if (IsSubPathOf(sourcePath, m_assetsRoot)) {
        Refresh();
        std::error_code ec;
        const auto rel = std::filesystem::relative(sourcePath, m_assetsRoot, ec);
        if (const auto* existing = FindByRelativePath(rel)) {
            outRecord = *existing;
            return true;
        }
        return EnsureMetaForFile(sourcePath, outRecord);
    }

    AssetType type = DetectAssetType(sourcePath);
    if (type == AssetType::Unknown) {
        type = hintType;
    }

    const char* subDir = "Misc";
    if (type == AssetType::Model)    subDir = "Models";
    if (type == AssetType::Texture)  subDir = "Textures";
    if (type == AssetType::Material) subDir = "Materials";
    if (type == AssetType::Scene)    subDir = "Scenes";

    const std::filesystem::path destDir = m_assetsRoot / subDir;
    std::error_code ec;
    std::filesystem::create_directories(destDir, ec);

    std::filesystem::path destPath = destDir / sourcePath.filename();
    if (std::filesystem::exists(destPath, ec)) {
        // 既存と同名・同サイズならそのまま再利用、異なる場合は別名保存
        const auto srcSize = std::filesystem::file_size(sourcePath, ec);
        const auto dstSize = std::filesystem::file_size(destPath, ec);
        if (srcSize != dstSize) {
            const std::string stem = sourcePath.stem().string();
            const std::string ext  = sourcePath.extension().string();
            for (int n = 1; n < 1000; ++n) {
                auto candidate = destDir / (stem + "_" + std::to_string(n) + ext);
                if (!std::filesystem::exists(candidate, ec)) {
                    destPath = candidate;
                    break;
                }
            }
            std::filesystem::copy_file(sourcePath, destPath, std::filesystem::copy_options::overwrite_existing, ec);
        }
    } else {
        std::filesystem::copy_file(sourcePath, destPath, std::filesystem::copy_options::overwrite_existing, ec);
    }

    if (ec) {
        return false;
    }

    Refresh();
    const auto rel = std::filesystem::relative(destPath, m_assetsRoot, ec);
    if (const auto* rec = FindByRelativePath(rel)) {
        outRecord = *rec;
        return true;
    }
    return false;
}

const AssetRecord* AssetDatabase::FindByGuid(const std::string& guid) const {
    auto it = m_guidToIndex.find(guid);
    if (it == m_guidToIndex.end() || it->second >= m_records.size()) {
        return nullptr;
    }
    return &m_records[it->second];
}

const AssetRecord* AssetDatabase::FindByRelativePath(const std::filesystem::path& relPath) const {
    auto it = m_relPathToIndex.find(JsonUtil::PathToUtf8(relPath));
    if (it == m_relPathToIndex.end() || it->second >= m_records.size()) {
        return nullptr;
    }
    return &m_records[it->second];
}

std::filesystem::path AssetDatabase::ResolvePath(const std::string& guid) const {
    if (const auto* rec = FindByGuid(guid)) {
        return m_assetsRoot / rec->relativePath;
    }
    return {};
}

Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> AssetDatabase::LoadTextureByGuid(
    const std::string& guid,
    bool srgb
) {
    if (guid.empty() || !m_device || !m_context) {
        return nullptr;
    }
    const std::string cacheKey = guid + (srgb ? "_srgb" : "_lin");
    if (auto it = m_textureCache.find(cacheKey); it != m_textureCache.end()) {
        return it->second;
    }
    const std::filesystem::path fullPath = ResolvePath(guid);
    if (fullPath.empty() || !std::filesystem::exists(fullPath)) {
        return nullptr;
    }
    auto srv = ModelLoader::LoadTextureFile(m_device, m_context, fullPath, srgb);
    if (srv) {
        m_textureCache[cacheKey] = srv;
    }
    return srv;
}

std::shared_ptr<ModelAsset> AssetDatabase::LoadModelAssetByGuid(
    const std::string& guid,
    std::string& outError
) {
    if (guid.empty() || !m_device || !m_context) {
        return nullptr;
    }
    if (auto it = m_modelCache.find(guid); it != m_modelCache.end()) {
        return it->second;
    }
    const std::filesystem::path fullPath = ResolvePath(guid);
    if (fullPath.empty() || !std::filesystem::exists(fullPath)) {
        outError = "Model asset not found for GUID: " + guid;
        return nullptr;
    }
    std::shared_ptr<ModelAsset> asset;
    if (!ModelLoader::LoadAssetOnly(m_device, m_context, fullPath, asset, outError)) {
        return nullptr;
    }
    asset->guid = guid;
    m_modelCache[guid] = asset;
    return asset;
}

bool AssetDatabase::LoadAnimationClipsByGuid(
    const std::string& guid,
    std::vector<AnimationClip>& outClips,
    std::string& outError
) {
    outClips.clear();
    if (guid.empty()) {
        outError = "Empty animation GUID.";
        return false;
    }
    if (auto it = m_animCache.find(guid); it != m_animCache.end()) {
        outClips = it->second;
        outError.clear();
        return true;
    }
    const std::filesystem::path fullPath = ResolvePath(guid);
    if (fullPath.empty() || !std::filesystem::exists(fullPath)) {
        outError = "Animation asset not found for GUID: " + guid;
        return false;
    }
    if (!ModelLoader::LoadAnimationClips(fullPath, outClips, outError)) {
        return false;
    }
    m_animCache[guid] = outClips;
    return true;
}
