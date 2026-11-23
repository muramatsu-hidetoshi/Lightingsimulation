#include "PresetManager.h"
#include "../Graphics/RenderContext.h"
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace {

bool ParseBool(const std::string& v, bool fallback) {
    if (v == "1" || v == "true")  return true;
    if (v == "0" || v == "false") return false;
    return fallback;
}

float ParseFloat(const std::string& v, float fallback) {
    try {
        return std::stof(v);
    } catch (...) {
        return fallback;
    }
}

DirectX::XMFLOAT3 ParseFloat3(const std::string& v, const DirectX::XMFLOAT3& fallback) {
    std::istringstream iss(v);
    float x = 0.0f, y = 0.0f, z = 0.0f;
    char c1 = 0, c2 = 0;
    if ((iss >> x >> c1 >> y >> c2 >> z) && c1 == ',' && c2 == ',') {
        return { x, y, z };
    }
    return fallback;
}

} // namespace

bool PresetManager::SavePreset(
    const std::filesystem::path& filePath,
    const RenderContext& ctx,
    const PipelineFlags& flags
) {
    std::error_code ec;
    if (filePath.has_parent_path()) {
        std::filesystem::create_directories(filePath.parent_path(), ec);
    }

    std::ofstream ofs(filePath);
    if (!ofs.is_open()) {
        return false;
    }

    auto writeF3 = [&](const char* key, const DirectX::XMFLOAT3& v) {
        ofs << key << "=" << v.x << "," << v.y << "," << v.z << "\n";
    };

    ofs << "shadowEnabled=" << (flags.shadowEnabled ? 1 : 0) << "\n";
    ofs << "ssaoEnabled=" << (flags.ssaoEnabled ? 1 : 0) << "\n";
    ofs << "ssrEnabled=" << (flags.ssrEnabled ? 1 : 0) << "\n";
    ofs << "edgeRimEnabled=" << (flags.edgeRimEnabled ? 1 : 0) << "\n";
    ofs << "bloomEnabled=" << (flags.bloomEnabled ? 1 : 0) << "\n";
    ofs << "exposure=" << flags.exposure << "\n";

    writeF3("sphereAlbedo", ctx.sphereAlbedo);
    ofs << "sphereMetallic=" << ctx.sphereMetallic << "\n";
    ofs << "sphereRoughness=" << ctx.sphereRoughness << "\n";
    ofs << "planeRoughness=" << ctx.planeRoughness << "\n";

    ofs << "iblIntensity=" << ctx.iblIntensity << "\n";
    ofs << "drawSkybox=" << (ctx.drawSkybox ? 1 : 0) << "\n";

    ofs << "toonBlend=" << ctx.toonBlend << "\n";
    ofs << "toonThreshold=" << ctx.toonThreshold << "\n";
    ofs << "toonSoftness=" << ctx.toonSoftness << "\n";
    ofs << "toonShadowFloor=" << ctx.toonShadowFloor << "\n";
    ofs << "toonIndirectSat=" << ctx.toonIndirectSat << "\n";
    ofs << "charaLightPitchScale=" << ctx.lightingLayers[1].pitchScale << "\n";
    writeF3("toonShadowTint", ctx.toonShadowTint);

    ofs << "shadowBias=" << ctx.shadowBias << "\n";
    ofs << "shadowNormalBias=" << ctx.shadowNormalBias << "\n";
    ofs << "shadowPcf=" << (ctx.shadowPcf ? 1 : 0) << "\n";

    ofs << "ssaoRadius=" << ctx.ssaoRadius << "\n";
    ofs << "ssaoBias=" << ctx.ssaoBias << "\n";
    ofs << "ssaoPower=" << ctx.ssaoPower << "\n";

    ofs << "ssrIntensity=" << ctx.ssrIntensity << "\n";
    ofs << "ssrMaxRoughness=" << ctx.ssrMaxRoughness << "\n";
    ofs << "ssrMaxDistance=" << ctx.ssrMaxDistance << "\n";
    ofs << "ssrStepSize=" << ctx.ssrStepSize << "\n";
    ofs << "ssrThickness=" << ctx.ssrThickness << "\n";

    ofs << "outlineEnabled=" << (ctx.outlineEnabled ? 1 : 0) << "\n";
    ofs << "outlineThickness=" << ctx.outlineThickness << "\n";
    ofs << "outlineDepthThreshold=" << ctx.outlineDepthThreshold << "\n";
    ofs << "outlineNormalThreshold=" << ctx.outlineNormalThreshold << "\n";
    writeF3("outlineColor", ctx.outlineColor);

    ofs << "rimEnabled=" << (ctx.rimEnabled ? 1 : 0) << "\n";
    ofs << "rimOffsetPx=" << ctx.rimOffsetPx << "\n";
    ofs << "rimDepthThreshold=" << ctx.rimDepthThreshold << "\n";
    ofs << "rimIntensity=" << ctx.rimIntensity << "\n";
    writeF3("rimColor", ctx.rimColor);

    ofs << "bloomThreshold=" << ctx.bloomThreshold << "\n";
    ofs << "bloomIntensity=" << ctx.bloomIntensity << "\n";
    ofs << "diffusionIntensity=" << ctx.diffusionIntensity << "\n";

    ofs << "gradeContrast=" << ctx.gradeContrast << "\n";
    ofs << "gradeSaturation=" << ctx.gradeSaturation << "\n";
    writeF3("gradeTint", ctx.gradeTint);
    ofs << "vignetteIntensity=" << ctx.vignetteIntensity << "\n";
    ofs << "chromaticAberration=" << ctx.chromaticAberration << "\n";

    return true;
}

bool PresetManager::LoadPreset(
    const std::filesystem::path& filePath,
    RenderContext& ctx,
    PipelineFlags& flags
) {
    std::ifstream ifs(filePath);
    if (!ifs.is_open()) {
        return false;
    }

    std::unordered_map<std::string, std::string> kv;
    std::string line;
    while (std::getline(ifs, line)) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        kv[line.substr(0, eq)] = line.substr(eq + 1);
    }

    auto getB  = [&](const char* k, bool& dst) { if (auto it = kv.find(k); it != kv.end()) dst = ParseBool(it->second, dst); };
    auto getF  = [&](const char* k, float& dst) { if (auto it = kv.find(k); it != kv.end()) dst = ParseFloat(it->second, dst); };
    auto getF3 = [&](const char* k, DirectX::XMFLOAT3& dst) { if (auto it = kv.find(k); it != kv.end()) dst = ParseFloat3(it->second, dst); };

    getB("shadowEnabled", flags.shadowEnabled);
    getB("ssaoEnabled", flags.ssaoEnabled);
    getB("ssrEnabled", flags.ssrEnabled);
    getB("edgeRimEnabled", flags.edgeRimEnabled);
    getB("bloomEnabled", flags.bloomEnabled);
    getF("exposure", flags.exposure);

    getF3("sphereAlbedo", ctx.sphereAlbedo);
    getF("sphereMetallic", ctx.sphereMetallic);
    getF("sphereRoughness", ctx.sphereRoughness);
    getF("planeRoughness", ctx.planeRoughness);

    getF("iblIntensity", ctx.iblIntensity);
    getB("drawSkybox", ctx.drawSkybox);

    getF("toonBlend", ctx.toonBlend);
    getF("toonThreshold", ctx.toonThreshold);
    getF("toonSoftness", ctx.toonSoftness);
    getF("toonShadowFloor", ctx.toonShadowFloor);
    getF("toonIndirectSat", ctx.toonIndirectSat);
    getF("charaLightPitchScale", ctx.lightingLayers[1].pitchScale);
    getF3("toonShadowTint", ctx.toonShadowTint);

    getF("shadowBias", ctx.shadowBias);
    getF("shadowNormalBias", ctx.shadowNormalBias);
    getB("shadowPcf", ctx.shadowPcf);

    getF("ssaoRadius", ctx.ssaoRadius);
    getF("ssaoBias", ctx.ssaoBias);
    getF("ssaoPower", ctx.ssaoPower);

    getF("ssrIntensity", ctx.ssrIntensity);
    getF("ssrMaxRoughness", ctx.ssrMaxRoughness);
    getF("ssrMaxDistance", ctx.ssrMaxDistance);
    getF("ssrStepSize", ctx.ssrStepSize);
    getF("ssrThickness", ctx.ssrThickness);

    getB("outlineEnabled", ctx.outlineEnabled);
    getF("outlineThickness", ctx.outlineThickness);
    getF("outlineDepthThreshold", ctx.outlineDepthThreshold);
    getF("outlineNormalThreshold", ctx.outlineNormalThreshold);
    getF3("outlineColor", ctx.outlineColor);

    getB("rimEnabled", ctx.rimEnabled);
    getF("rimOffsetPx", ctx.rimOffsetPx);
    getF("rimDepthThreshold", ctx.rimDepthThreshold);
    getF("rimIntensity", ctx.rimIntensity);
    getF3("rimColor", ctx.rimColor);

    getF("bloomThreshold", ctx.bloomThreshold);
    getF("bloomIntensity", ctx.bloomIntensity);
    getF("diffusionIntensity", ctx.diffusionIntensity);

    getF("gradeContrast", ctx.gradeContrast);
    getF("gradeSaturation", ctx.gradeSaturation);
    getF3("gradeTint", ctx.gradeTint);
    getF("vignetteIntensity", ctx.vignetteIntensity);
    getF("chromaticAberration", ctx.chromaticAberration);

    return true;
}

void PresetManager::ApplyRealisticPBR(RenderContext& ctx, PipelineFlags& flags) {
    flags.shadowEnabled  = true;
    flags.ssaoEnabled    = true;
    flags.ssrEnabled     = true;
    flags.edgeRimEnabled = false;
    flags.bloomEnabled   = true;
    flags.exposure       = 0.85f;

    ctx.sphereAlbedo       = { 0.72f, 0.22f, 0.18f };
    ctx.sphereMetallic     = 0.15f;
    ctx.sphereRoughness    = 0.28f;
    ctx.planeRoughness     = 0.30f;
    ctx.iblIntensity       = 0.75f;
    ctx.drawSkybox         = false;
    ctx.toonBlend          = 0.0f;
    ctx.ssaoPower          = 2.2f;
    ctx.ssrIntensity       = 1.0f;
    ctx.bloomThreshold     = 1.2f;
    ctx.bloomIntensity     = 0.45f;
    ctx.diffusionIntensity = 0.05f;
    ctx.gradeContrast      = 1.18f;
    ctx.gradeSaturation    = 0.92f;
    ctx.gradeTint          = { 0.96f, 0.98f, 1.02f };
    ctx.vignetteIntensity  = 0.45f;
    ctx.chromaticAberration = 0.002f;
}

void PresetManager::ApplyAnime25D(RenderContext& ctx, PipelineFlags& flags) {
    flags.shadowEnabled  = true;
    flags.ssaoEnabled    = true;
    flags.ssrEnabled     = false;
    flags.edgeRimEnabled = true;
    flags.bloomEnabled   = true;
    flags.exposure       = 1.05f;

    ctx.sphereAlbedo        = { 0.92f, 0.35f, 0.30f };
    ctx.sphereMetallic      = 0.05f;
    ctx.sphereRoughness     = 0.35f;
    ctx.planeRoughness      = 0.65f;
    ctx.iblIntensity        = 1.0f;
    ctx.drawSkybox          = true;
    ctx.toonBlend           = 1.0f;
    ctx.toonThreshold       = 0.38f;
    ctx.toonSoftness        = 0.03f;
    ctx.toonShadowFloor     = 0.30f;
    ctx.toonIndirectSat     = 1.45f;
    ctx.lightingLayers[1].pitchScale = 0.30f;
    ctx.toonShadowTint      = { 0.72f, 0.78f, 1.10f };
    ctx.outlineEnabled      = true;
    ctx.outlineThickness    = 1.5f;
    ctx.rimEnabled          = true;
    ctx.rimIntensity        = 2.5f;
    ctx.bloomThreshold      = 1.0f;
    ctx.bloomIntensity      = 0.5f;
    ctx.diffusionIntensity  = 0.25f;
    ctx.gradeContrast       = 1.04f;
    ctx.gradeSaturation     = 1.15f;
    ctx.gradeTint           = { 1.0f, 1.0f, 1.0f };
    ctx.vignetteIntensity   = 0.15f;
    ctx.chromaticAberration = 0.001f;
}

void PresetManager::ApplyCyberMirror(RenderContext& ctx, PipelineFlags& flags) {
    flags.shadowEnabled  = true;
    flags.ssaoEnabled    = true;
    flags.ssrEnabled     = true;
    flags.edgeRimEnabled = true;
    flags.bloomEnabled   = true;
    flags.exposure       = 1.10f;

    ctx.sphereAlbedo        = { 0.85f, 0.88f, 0.95f };
    ctx.sphereMetallic      = 0.95f;
    ctx.sphereRoughness     = 0.08f;
    ctx.planeRoughness      = 0.10f;
    ctx.iblIntensity        = 1.2f;
    ctx.drawSkybox          = true;
    ctx.toonBlend           = 0.0f;
    ctx.ssrIntensity        = 1.5f;
    ctx.outlineEnabled      = false;
    ctx.rimEnabled          = true;
    ctx.rimIntensity        = 4.0f;
    ctx.rimColor            = { 0.3f, 0.85f, 1.0f };
    ctx.bloomThreshold      = 0.85f;
    ctx.bloomIntensity      = 1.1f;
    ctx.diffusionIntensity  = 0.20f;
    ctx.gradeContrast       = 1.20f;
    ctx.gradeSaturation     = 1.15f;
    ctx.gradeTint           = { 0.95f, 1.0f, 1.05f };
    ctx.vignetteIntensity   = 0.35f;
    ctx.chromaticAberration = 0.005f;
}

std::vector<std::string> PresetManager::ListPresetFiles(const std::filesystem::path& dir) {
    std::vector<std::string> result;
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec)) {
        return result;
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (entry.is_regular_file() && entry.path().extension() == ".cfg") {
            result.push_back(entry.path().filename().string());
        }
    }
    return result;
}
