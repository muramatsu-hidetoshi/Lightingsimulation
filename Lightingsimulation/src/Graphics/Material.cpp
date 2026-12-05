#include "Material.h"
#include "Mesh.h"
#include "../Core/AssetDatabase.h"
#include "../Core/JsonUtil.h"

const char* GetShadingModelName(MaterialShadingModel model) {
    switch (model) {
    case MaterialShadingModel::Unlit:                return "0: Unlit";
    case MaterialShadingModel::StandardPBR:          return "1: Standard PBR";
    case MaterialShadingModel::Toon25D:              return "2: 2.5D Toon";
    case MaterialShadingModel::MatCapClay:           return "3: MatCap / Clay";
    case MaterialShadingModel::Hologram:             return "4: Hologram";
    case MaterialShadingModel::RimAnime:             return "5: Rim Light / Anime";
    case MaterialShadingModel::FlatFaceted:          return "6: Flat / Faceted";
    case MaterialShadingModel::SubsurfaceScattering: return "7: Subsurface (SSS)";
    case MaterialShadingModel::Painterly:            return "8: Painterly";
    case MaterialShadingModel::ComicHalftone:        return "9: Comic (Dots & Hatch)";
    default:                                         return "Unknown";
    }
}

MaterialInstanceData Material::ToGpuData() const {
    MaterialInstanceData d{};
    d.clayBaseColor       = clayBaseColor;
    d.clayRimPower        = clayRimPower;
    d.hologramColor       = hologramColor;
    d.hologramScanFreq    = hologramScanFreq;
    d.hologramSpeed       = hologramSpeed;
    d.animeRimColor       = animeRimColor;
    d.animeRimPower       = animeRimPower;
    d.animeRimIntensity   = animeRimIntensity;
    d.sssColor            = sssColor;
    d.sssWrap             = sssWrap;
    d.sssStrength         = sssStrength;
    d.painterlyBands      = painterlyBands;
    d.painterlyBrushScale = painterlyBrushScale;
    d.painterlyJitter     = painterlyJitter;
    d.comicInkColor       = comicInkColor;
    d.comicDotScale       = comicDotScale;
    d.comicHatchScale     = comicHatchScale;
    d.comicDotThreshold   = comicDotThreshold;
    d.comicHatchThreshold = comicHatchThreshold;
    return d;
}

std::shared_ptr<Material> Material::Clone(const std::string& newName) const {
    auto copy = std::make_shared<Material>(*this);
    if (!newName.empty()) {
        copy->name = newName;
    } else {
        copy->name = name + " (Unique)";
    }
    return copy;
}

std::shared_ptr<Material> Material::FromModelMaterial(const ModelMaterial& src) {
    auto mat = std::make_shared<Material>();
    mat->name                 = src.name.empty() ? "ModelMaterial" : src.name;
    mat->shadingModel         = MaterialShadingModel::StandardPBR;
    mat->baseColor            = src.baseColor;
    mat->metallic             = src.metallicFactor;
    mat->roughness            = src.roughnessFactor;
    mat->uvScale              = src.uvScale;
    mat->uvOffset             = src.uvOffset;
    mat->albedoSrv            = src.albedoSrv;
    mat->normalSrv            = src.normalSrv;
    mat->metallicRoughnessSrv = src.metallicRoughnessSrv;
    return mat;
}

nlohmann::json Material::ToJson() const {
    return nlohmann::json{
        { "name",                name },
        { "shadingModel",        static_cast<uint32_t>(shadingModel) },
        { "baseColor",           baseColor },
        { "metallic",            metallic },
        { "roughness",           roughness },
        { "transparent",         transparent },
        { "opacity",             opacity },
        { "uvScale",             uvScale },
        { "uvOffset",            uvOffset },
        { "clayBaseColor",       clayBaseColor },
        { "clayRimPower",        clayRimPower },
        { "hologramColor",       hologramColor },
        { "hologramScanFreq",    hologramScanFreq },
        { "hologramSpeed",       hologramSpeed },
        { "hologramDither",      hologramDither },
        { "animeRimColor",       animeRimColor },
        { "animeRimPower",       animeRimPower },
        { "animeRimIntensity",   animeRimIntensity },
        { "sssColor",            sssColor },
        { "sssWrap",             sssWrap },
        { "sssStrength",         sssStrength },
        { "painterlyBands",      painterlyBands },
        { "painterlyBrushScale", painterlyBrushScale },
        { "painterlyJitter",     painterlyJitter },
        { "comicInkColor",       comicInkColor },
        { "comicDotScale",       comicDotScale },
        { "comicHatchScale",     comicHatchScale },
        { "comicDotThreshold",   comicDotThreshold },
        { "comicHatchThreshold", comicHatchThreshold },
        { "albedoTexGuid",       albedoTexGuid },
        { "normalTexGuid",       normalTexGuid },
        { "mrTexGuid",           mrTexGuid },
    };
}

void Material::FromJson(const nlohmann::json& j, AssetDatabase* assetDb) {
    name                = JsonUtil::GetOr<std::string>(j, "name", name);
    shadingModel        = static_cast<MaterialShadingModel>(JsonUtil::GetOr<uint32_t>(j, "shadingModel", static_cast<uint32_t>(shadingModel)));
    baseColor           = JsonUtil::GetOr<DirectX::XMFLOAT3>(j, "baseColor", baseColor);
    metallic            = JsonUtil::GetOr<float>(j, "metallic", metallic);
    roughness           = JsonUtil::GetOr<float>(j, "roughness", roughness);
    transparent         = JsonUtil::GetOr<bool>(j, "transparent", transparent);
    opacity             = JsonUtil::GetOr<float>(j, "opacity", opacity);
    uvScale             = JsonUtil::GetOr<DirectX::XMFLOAT2>(j, "uvScale", uvScale);
    uvOffset            = JsonUtil::GetOr<DirectX::XMFLOAT2>(j, "uvOffset", uvOffset);
    clayBaseColor       = JsonUtil::GetOr<DirectX::XMFLOAT3>(j, "clayBaseColor", clayBaseColor);
    clayRimPower        = JsonUtil::GetOr<float>(j, "clayRimPower", clayRimPower);
    hologramColor       = JsonUtil::GetOr<DirectX::XMFLOAT3>(j, "hologramColor", hologramColor);
    hologramScanFreq    = JsonUtil::GetOr<float>(j, "hologramScanFreq", hologramScanFreq);
    hologramSpeed       = JsonUtil::GetOr<float>(j, "hologramSpeed", hologramSpeed);
    hologramDither      = JsonUtil::GetOr<float>(j, "hologramDither", hologramDither);
    animeRimColor       = JsonUtil::GetOr<DirectX::XMFLOAT3>(j, "animeRimColor", animeRimColor);
    animeRimPower       = JsonUtil::GetOr<float>(j, "animeRimPower", animeRimPower);
    animeRimIntensity   = JsonUtil::GetOr<float>(j, "animeRimIntensity", animeRimIntensity);
    sssColor            = JsonUtil::GetOr<DirectX::XMFLOAT3>(j, "sssColor", sssColor);
    sssWrap             = JsonUtil::GetOr<float>(j, "sssWrap", sssWrap);
    sssStrength         = JsonUtil::GetOr<float>(j, "sssStrength", sssStrength);
    painterlyBands      = JsonUtil::GetOr<float>(j, "painterlyBands", painterlyBands);
    painterlyBrushScale = JsonUtil::GetOr<float>(j, "painterlyBrushScale", painterlyBrushScale);
    painterlyJitter     = JsonUtil::GetOr<float>(j, "painterlyJitter", painterlyJitter);
    comicInkColor       = JsonUtil::GetOr<DirectX::XMFLOAT3>(j, "comicInkColor", comicInkColor);
    comicDotScale       = JsonUtil::GetOr<float>(j, "comicDotScale", comicDotScale);
    comicHatchScale     = JsonUtil::GetOr<float>(j, "comicHatchScale", comicHatchScale);
    comicDotThreshold   = JsonUtil::GetOr<float>(j, "comicDotThreshold", comicDotThreshold);
    comicHatchThreshold = JsonUtil::GetOr<float>(j, "comicHatchThreshold", comicHatchThreshold);

    albedoTexGuid = JsonUtil::GetOr<std::string>(j, "albedoTexGuid", "");
    normalTexGuid = JsonUtil::GetOr<std::string>(j, "normalTexGuid", "");
    mrTexGuid     = JsonUtil::GetOr<std::string>(j, "mrTexGuid", "");

    // GUID が指定されている場合のみ上書きロード（空なら埋め込みテクスチャを維持）
    if (assetDb) {
        if (!albedoTexGuid.empty()) {
            if (auto srv = assetDb->LoadTextureByGuid(albedoTexGuid, true)) {
                albedoSrv = srv;
            }
        }
        if (!normalTexGuid.empty()) {
            if (auto srv = assetDb->LoadTextureByGuid(normalTexGuid, false)) {
                normalSrv = srv;
            }
        }
        if (!mrTexGuid.empty()) {
            if (auto srv = assetDb->LoadTextureByGuid(mrTexGuid, false)) {
                metallicRoughnessSrv = srv;
            }
        }
    }
}
