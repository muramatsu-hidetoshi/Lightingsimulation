#pragma once

#include <d3d11.h>
#include <wrl/client.h>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct ModelAsset;
struct AnimationClip;

enum class AssetType : uint32_t {
    Unknown  = 0,
    Model    = 1,
    Texture  = 2,
    Material = 3,
    Scene    = 4,
};

struct AssetRecord {
    std::string           guid;
    AssetType             type = AssetType::Unknown;
    std::filesystem::path relativePath; // assets/ からの相対パス
    std::string           name;         // 表示用ファイル名 (UTF-8)
};

/// 専用フォルダ (assets/) 配下のアセットを .meta (GUID) で管理・キャッシュするデータベース。
class AssetDatabase {
public:
    bool Initialize(
        ID3D11Device* device,
        ID3D11DeviceContext* context,
        const std::filesystem::path& assetsRoot = "assets"
    );

    /// assets/ 配下を再帰スキャンし、未登録ファイルに .meta (GUID) を自動発行する。
    void Refresh();

    /// 外部ファイルを assets/ 配下へコピー（既に配下ならそのまま登録）してレコードを返す。
    bool ImportFile(
        const std::filesystem::path& sourcePath,
        AssetRecord& outRecord,
        AssetType hintType = AssetType::Unknown
    );

    const AssetRecord* FindByGuid(const std::string& guid) const;
    const AssetRecord* FindByRelativePath(const std::filesystem::path& relPath) const;
    const std::vector<AssetRecord>& GetRecords() const { return m_records; }
    const std::filesystem::path&    GetAssetsRoot() const { return m_assetsRoot; }

    /// GUID から絶対パスを解決する。
    std::filesystem::path ResolvePath(const std::string& guid) const;

    /// GUID からテクスチャ SRV を取得（キャッシュあり）。
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> LoadTextureByGuid(
        const std::string& guid,
        bool srgb
    );

    /// GUID から ModelAsset を取得（キャッシュあり）。
    std::shared_ptr<ModelAsset> LoadModelAssetByGuid(
        const std::string& guid,
        std::string& outError
    );

    /// GUID からアニメーションクリップ配列のみを取得（キャッシュあり）。
    bool LoadAnimationClipsByGuid(
        const std::string& guid,
        std::vector<AnimationClip>& outClips,
        std::string& outError
    );

    static AssetType DetectAssetType(const std::filesystem::path& path);
    static const char* GetAssetTypeLabel(AssetType type);

private:
    bool EnsureMetaForFile(const std::filesystem::path& fullPath, AssetRecord& outRecord);

    ID3D11Device*        m_device  = nullptr;
    ID3D11DeviceContext* m_context = nullptr;
    std::filesystem::path m_assetsRoot = "assets";

    std::vector<AssetRecord>                  m_records;
    std::unordered_map<std::string, size_t>   m_guidToIndex;
    std::unordered_map<std::string, size_t>   m_relPathToIndex;

    std::unordered_map<std::string, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>> m_textureCache;
    std::unordered_map<std::string, std::shared_ptr<ModelAsset>>                      m_modelCache;
    std::unordered_map<std::string, std::vector<AnimationClip>>                       m_animCache;
};
