#pragma once

#include <filesystem>
#include <string>
#include <vector>

struct RenderContext;

/// パイプラインの ON/OFF とパラメータをプリセットとして保存・読込する管理クラス。
struct PipelineFlags {
    bool  shadowEnabled  = true;
    bool  ssaoEnabled    = true;
    bool  ssrEnabled     = true;
    bool  edgeRimEnabled = true;
    bool  bloomEnabled   = true;
    float exposure       = 1.0f;
};

class PresetManager {
public:
    static bool SavePreset(
        const std::filesystem::path& filePath,
        const RenderContext& ctx,
        const PipelineFlags& flags
    );

    static bool LoadPreset(
        const std::filesystem::path& filePath,
        RenderContext& ctx,
        PipelineFlags& flags
    );

    /// 内蔵デモプリセットを適用する。
    static void ApplyRealisticPBR(RenderContext& ctx, PipelineFlags& flags);
    static void ApplyAnime25D(RenderContext& ctx, PipelineFlags& flags);
    static void ApplyCyberMirror(RenderContext& ctx, PipelineFlags& flags);

    static std::vector<std::string> ListPresetFiles(const std::filesystem::path& dir = "presets");
};
