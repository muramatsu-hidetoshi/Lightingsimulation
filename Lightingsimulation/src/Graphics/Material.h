#pragma once

#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <nlohmann/json.hpp>
#include <memory>
#include <string>

struct ModelMaterial;
class AssetDatabase;

/// G-Buffer RT2.r (MaterialID) に対応するシェーディングモデル。
enum class MaterialShadingModel : uint32_t {
    Unlit                = 0,
    StandardPBR          = 1,
    Toon25D              = 2,
    MatCapClay           = 3,
    Hologram             = 4,
    RimAnime             = 5,
    FlatFaceted          = 6,
    SubsurfaceScattering = 7,
    Painterly            = 8,
    ComicHalftone        = 9,
    Count
};

/// シェーディングモデル表示名（UI コンボボックス用）。
const char* GetShadingModelName(MaterialShadingModel model);

/// LightingPass の StructuredBuffer<MaterialInstanceData> へ転送する 16 バイト整列データ。
struct alignas(16) MaterialInstanceData {
    DirectX::XMFLOAT3 clayBaseColor{ 0.78f, 0.72f, 0.68f };
    float             clayRimPower = 2.5f;

    DirectX::XMFLOAT3 hologramColor{ 0.15f, 0.85f, 1.0f };
    float             hologramScanFreq = 25.0f;

    DirectX::XMFLOAT3 animeRimColor{ 1.0f, 0.95f, 0.85f };
    float             hologramSpeed = 3.0f;

    DirectX::XMFLOAT3 sssColor{ 1.0f, 0.25f, 0.15f };
    float             animeRimPower = 3.5f;

    float             animeRimIntensity = 1.6f;
    float             sssWrap           = 0.45f;
    float             sssStrength       = 0.85f;
    float             painterlyBands    = 4.0f;

    float             painterlyBrushScale = 18.0f;
    float             painterlyJitter     = 0.25f;
    float             comicDotScale       = 10.0f;
    float             comicHatchScale     = 6.0f;

    DirectX::XMFLOAT3 comicInkColor{ 0.06f, 0.05f, 0.08f };
    float             comicDotThreshold   = 0.65f;

    float             comicHatchThreshold = 0.35f;
    float             pad0                = 0.0f;
    float             pad1                = 0.0f;
    float             pad2                = 0.0f;
};

/// 共有・個別化（Make Unique）可能なマテリアルデータ。
struct Material {
    std::string          name         = "DefaultMaterial";
    MaterialShadingModel shadingModel = MaterialShadingModel::StandardPBR;

    DirectX::XMFLOAT3    baseColor{ 1.0f, 1.0f, 1.0f };
    float                metallic    = 1.0f;
    float                roughness   = 1.0f;
    bool                 transparent = false;
    float                opacity     = 0.5f;

    DirectX::XMFLOAT2    uvScale{ 1.0f, 1.0f };
    DirectX::XMFLOAT2    uvOffset{ 0.0f, 0.0f };

    // シェーディングモデル別パラメータ（インスタンス固有）
    DirectX::XMFLOAT3    clayBaseColor{ 0.78f, 0.72f, 0.68f };
    float                clayRimPower = 2.5f;

    DirectX::XMFLOAT3    hologramColor{ 0.15f, 0.85f, 1.0f };
    float                hologramScanFreq = 25.0f;
    float                hologramSpeed    = 3.0f;
    float                hologramDither   = 0.45f;

    DirectX::XMFLOAT3    animeRimColor{ 1.0f, 0.95f, 0.85f };
    float                animeRimPower     = 3.5f;
    float                animeRimIntensity = 1.6f;

    DirectX::XMFLOAT3    sssColor{ 1.0f, 0.25f, 0.15f };
    float                sssWrap     = 0.45f;
    float                sssStrength = 0.85f;

    float                painterlyBands      = 4.0f;
    float                painterlyBrushScale = 18.0f;
    float                painterlyJitter     = 0.25f;

    // Comic Halftone & Cross-Hatching (ID 9)
    DirectX::XMFLOAT3    comicInkColor{ 0.06f, 0.05f, 0.08f };
    float                comicDotScale       = 10.0f;
    float                comicHatchScale     = 6.0f;
    float                comicDotThreshold   = 0.65f;
    float                comicHatchThreshold = 0.35f;

    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> albedoSrv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> normalSrv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> metallicRoughnessSrv;

    std::string albedoTexGuid;
    std::string normalTexGuid;
    std::string mrTexGuid;

    /// JSON シリアライズ / デシリアライズ（テクスチャ GUID 復元対応）。
    nlohmann::json ToJson() const;
    void           FromJson(const nlohmann::json& j, AssetDatabase* assetDb);

    /// GPU StructuredBuffer 用データへ変換する。
    MaterialInstanceData ToGpuData() const;

    /// 同じ設定・テクスチャ参照を持つ独立したコピーを生成する（Make Unique 用）。
    std::shared_ptr<Material> Clone(const std::string& newName = "") const;

    /// モデル読み込み時の ModelMaterial から Material インスタンスを生成する。
    static std::shared_ptr<Material> FromModelMaterial(const ModelMaterial& src);
};
