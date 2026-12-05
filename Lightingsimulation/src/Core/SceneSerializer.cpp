#include "SceneSerializer.h"
#include "AssetDatabase.h"
#include "JsonUtil.h"
#include "../Graphics/Material.h"
#include "../Graphics/Mesh.h"
#include "../Graphics/ModelLoader.h"
#include "../Graphics/RenderContext.h"
#include "../Passes/BloomPass.h"
#include "../Passes/EdgeRimPass.h"
#include "../Passes/LightingPass.h"
#include "../Passes/ShadowPass.h"
#include "../Passes/SSAOPass.h"
#include "../Passes/SSRPass.h"
#include "../Passes/ToneMapPass.h"
#include "../Scene/Scene.h"
#include "../UI/EditorState.h"
#include <unordered_map>

using namespace DirectX;

namespace {

nlohmann::json SerializeRenderSettings(const RenderContext& ctx, const PipelinePasses& passes) {
    nlohmann::json layersJson = nlohmann::json::array();
    for (const auto& l : ctx.lightingLayers) {
        layersJson.push_back(nlohmann::json{
            { "name",           l.name },
            { "directScale",    l.directScale },
            { "iblScale",       l.iblScale },
            { "shadowStrength", l.shadowStrength },
            { "pitchScale",     l.pitchScale },
            { "tintColor",      l.tintColor },
        });
    }

    auto curveToJson = [](const ToonCurve& c) {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& pt : c.points) {
            arr.push_back(nlohmann::json::array({ pt.x, pt.y }));
        }
        return arr;
    };

    return nlohmann::json{
        { "shadowEnabled",       passes.shadow ? passes.shadow->enabled : true },
        { "ssaoEnabled",         passes.ssao ? passes.ssao->enabled : true },
        { "ssrEnabled",          passes.ssr ? passes.ssr->enabled : true },
        { "edgeRimEnabled",      passes.edgeRim ? passes.edgeRim->enabled : true },
        { "bloomEnabled",        passes.bloom ? passes.bloom->enabled : true },
        { "exposure",            passes.toneMap ? passes.toneMap->exposure : 1.0f },
        { "debugView",           static_cast<int>(ctx.debugView) },
        { "iblIntensity",        ctx.iblIntensity },
        { "iblRotation",         ctx.iblRotation },
        { "hdrEnvPath",          ctx.hdrEnvPath },
        { "drawSkybox",          ctx.drawSkybox },
        { "toonBlend",           ctx.toonBlend },
        { "toonThreshold",       ctx.toonThreshold },
        { "toonSoftness",        ctx.toonSoftness },
        { "toonShadowFloor",          ctx.toonShadowFloor },
        { "toonIndirectSat",          ctx.toonIndirectSat },
        { "toonIndirectCurveEnabled", ctx.toonIndirectCurveEnabled },
        { "toonDirectStepMode",       ctx.toonDirectCurve.stepMode },
        { "toonIndirectStepMode",     ctx.toonIndirectCurve.stepMode },
        { "toonDirectCurve",          curveToJson(ctx.toonDirectCurve) },
        { "toonIndirectCurve",        curveToJson(ctx.toonIndirectCurve) },
        { "toonShadowTint",           ctx.toonShadowTint },
        { "lightingLayers",      std::move(layersJson) },
        { "shadowBias",          ctx.shadowBias },
        { "shadowNormalBias",    ctx.shadowNormalBias },
        { "shadowPcf",           ctx.shadowPcf },
        { "ssaoRadius",          ctx.ssaoRadius },
        { "ssaoBias",            ctx.ssaoBias },
        { "ssaoPower",           ctx.ssaoPower },
        { "ssrMaxDistance",      ctx.ssrMaxDistance },
        { "ssrStepSize",         ctx.ssrStepSize },
        { "ssrThickness",        ctx.ssrThickness },
        { "ssrMaxRoughness",     ctx.ssrMaxRoughness },
        { "ssrIntensity",        ctx.ssrIntensity },
        { "outlineEnabled",      ctx.outlineEnabled },
        { "outlineThickness",    ctx.outlineThickness },
        { "outlineDepthThresh",  ctx.outlineDepthThreshold },
        { "outlineNormalThresh", ctx.outlineNormalThreshold },
        { "outlineColor",        ctx.outlineColor },
        { "rimEnabled",          ctx.rimEnabled },
        { "rimOffsetPx",         ctx.rimOffsetPx },
        { "rimDepthThresh",      ctx.rimDepthThreshold },
        { "rimIntensity",        ctx.rimIntensity },
        { "rimColor",            ctx.rimColor },
        { "bloomThreshold",      ctx.bloomThreshold },
        { "bloomIntensity",      ctx.bloomIntensity },
        { "diffusionIntensity",  ctx.diffusionIntensity },
        { "fogEnabled",          ctx.fogEnabled },
        { "fogDensity",          ctx.fogDensity },
        { "fogScattering",       ctx.fogScattering },
        { "fogAnisotropy",       ctx.fogAnisotropy },
        { "fogHeightFalloff",    ctx.fogHeightFalloff },
        { "fogBaseHeight",       ctx.fogBaseHeight },
        { "fogMaxDistance",      ctx.fogMaxDistance },
        { "fogSteps",            ctx.fogSteps },
        { "fogColor",            ctx.fogColor },
        { "gradeContrast",       ctx.gradeContrast },
        { "gradeSaturation",     ctx.gradeSaturation },
        { "gradeTint",           ctx.gradeTint },
        { "vignetteIntensity",   ctx.vignetteIntensity },
        { "chromaticAberration", ctx.chromaticAberration },
        { "smaaEnabled",         ctx.smaaEnabled },
        { "smaaThreshold",       ctx.smaaThreshold },
        { "smaaMaxSearchSteps",  ctx.smaaMaxSearchSteps },
    };
}

void DeserializeRenderSettings(const nlohmann::json& j, RenderContext& ctx, const PipelinePasses& passes) {
    if (!j.is_object()) {
        return;
    }
    if (passes.shadow)  passes.shadow->enabled   = JsonUtil::GetOr<bool>(j, "shadowEnabled", passes.shadow->enabled);
    if (passes.ssao)    passes.ssao->enabled     = JsonUtil::GetOr<bool>(j, "ssaoEnabled", passes.ssao->enabled);
    if (passes.ssr)     passes.ssr->enabled      = JsonUtil::GetOr<bool>(j, "ssrEnabled", passes.ssr->enabled);
    if (passes.edgeRim) passes.edgeRim->enabled  = JsonUtil::GetOr<bool>(j, "edgeRimEnabled", passes.edgeRim->enabled);
    if (passes.bloom)   passes.bloom->enabled    = JsonUtil::GetOr<bool>(j, "bloomEnabled", passes.bloom->enabled);
    if (passes.toneMap) passes.toneMap->exposure = JsonUtil::GetOr<float>(j, "exposure", passes.toneMap->exposure);

    ctx.debugView            = static_cast<DebugViewMode>(JsonUtil::GetOr<int>(j, "debugView", static_cast<int>(ctx.debugView)));
    ctx.iblIntensity         = JsonUtil::GetOr<float>(j, "iblIntensity", ctx.iblIntensity);
    ctx.iblRotation          = JsonUtil::GetOr<float>(j, "iblRotation", ctx.iblRotation);
    ctx.hdrEnvPath           = JsonUtil::GetOr<std::string>(j, "hdrEnvPath", "");
    ctx.drawSkybox           = JsonUtil::GetOr<bool>(j, "drawSkybox", ctx.drawSkybox);
    if (passes.lighting) {
        if (!ctx.hdrEnvPath.empty()) {
            if (!passes.lighting->GetIBL().LoadFromHdr(ctx.device, ctx.context, ctx.hdrEnvPath)) {
                passes.lighting->GetIBL().ResetToProcedural(ctx.device, ctx.context, ctx.lightDir);
                ctx.hdrEnvPath.clear();
            }
        } else {
            passes.lighting->GetIBL().ResetToProcedural(ctx.device, ctx.context, ctx.lightDir);
        }
    }
    ctx.toonBlend            = JsonUtil::GetOr<float>(j, "toonBlend", ctx.toonBlend);
    ctx.toonThreshold        = JsonUtil::GetOr<float>(j, "toonThreshold", ctx.toonThreshold);
    ctx.toonSoftness         = JsonUtil::GetOr<float>(j, "toonSoftness", ctx.toonSoftness);
    ctx.toonShadowFloor          = JsonUtil::GetOr<float>(j, "toonShadowFloor", ctx.toonShadowFloor);
    ctx.toonIndirectSat          = JsonUtil::GetOr<float>(j, "toonIndirectSat", ctx.toonIndirectSat);
    ctx.toonIndirectCurveEnabled = JsonUtil::GetOr<bool>(j, "toonIndirectCurveEnabled", ctx.toonIndirectCurveEnabled);
    ctx.toonDirectCurve.stepMode = JsonUtil::GetOr<bool>(j, "toonDirectStepMode", ctx.toonDirectCurve.stepMode);
    ctx.toonIndirectCurve.stepMode = JsonUtil::GetOr<bool>(j, "toonIndirectStepMode", ctx.toonIndirectCurve.stepMode);
    ctx.toonShadowTint           = JsonUtil::GetOr<XMFLOAT3>(j, "toonShadowTint", ctx.toonShadowTint);
    auto loadCurve = [&](const char* key, ToonCurve& curve) {
        if (j.contains(key) && j[key].is_array() && !j[key].empty()) {
            curve.points.clear();
            for (const auto& pt : j[key]) {
                if (pt.is_array() && pt.size() >= 2) {
                    curve.points.push_back({ pt[0].get<float>(), pt[1].get<float>() });
                }
            }
            if (curve.points.empty()) {
                curve = ToonCurve::MakeSteps(3);
            }
        }
    };
    loadCurve("toonDirectCurve", ctx.toonDirectCurve);
    loadCurve("toonIndirectCurve", ctx.toonIndirectCurve);
    ctx.toonCurveDirty = true;
    if (j.contains("charaLightPitchScale")) {
        ctx.lightingLayers[1].pitchScale = JsonUtil::GetOr<float>(j, "charaLightPitchScale", ctx.lightingLayers[1].pitchScale);
    }
    if (j.contains("lightingLayers") && j["lightingLayers"].is_array()) {
        const auto& arr = j["lightingLayers"];
        for (size_t i = 0; i < (std::min)(arr.size(), RenderContext::kMaxLightingLayers); ++i) {
            auto& l = ctx.lightingLayers[i];
            l.name           = JsonUtil::GetOr<std::string>(arr[i], "name", l.name);
            l.directScale    = JsonUtil::GetOr<float>(arr[i], "directScale", l.directScale);
            l.iblScale       = JsonUtil::GetOr<float>(arr[i], "iblScale", l.iblScale);
            l.shadowStrength = JsonUtil::GetOr<float>(arr[i], "shadowStrength", l.shadowStrength);
            l.pitchScale     = JsonUtil::GetOr<float>(arr[i], "pitchScale", l.pitchScale);
            l.tintColor      = JsonUtil::GetOr<XMFLOAT3>(arr[i], "tintColor", l.tintColor);
        }
    }
    ctx.shadowBias           = JsonUtil::GetOr<float>(j, "shadowBias", ctx.shadowBias);
    ctx.shadowNormalBias     = JsonUtil::GetOr<float>(j, "shadowNormalBias", ctx.shadowNormalBias);
    ctx.shadowPcf            = JsonUtil::GetOr<bool>(j, "shadowPcf", ctx.shadowPcf);
    ctx.ssaoRadius           = JsonUtil::GetOr<float>(j, "ssaoRadius", ctx.ssaoRadius);
    ctx.ssaoBias             = JsonUtil::GetOr<float>(j, "ssaoBias", ctx.ssaoBias);
    ctx.ssaoPower            = JsonUtil::GetOr<float>(j, "ssaoPower", ctx.ssaoPower);
    ctx.ssrMaxDistance       = JsonUtil::GetOr<float>(j, "ssrMaxDistance", ctx.ssrMaxDistance);
    ctx.ssrStepSize          = JsonUtil::GetOr<float>(j, "ssrStepSize", ctx.ssrStepSize);
    ctx.ssrThickness         = JsonUtil::GetOr<float>(j, "ssrThickness", ctx.ssrThickness);
    ctx.ssrMaxRoughness      = JsonUtil::GetOr<float>(j, "ssrMaxRoughness", ctx.ssrMaxRoughness);
    ctx.ssrIntensity         = JsonUtil::GetOr<float>(j, "ssrIntensity", ctx.ssrIntensity);
    ctx.outlineEnabled       = JsonUtil::GetOr<bool>(j, "outlineEnabled", ctx.outlineEnabled);
    ctx.outlineThickness     = JsonUtil::GetOr<float>(j, "outlineThickness", ctx.outlineThickness);
    ctx.outlineDepthThreshold  = JsonUtil::GetOr<float>(j, "outlineDepthThresh", ctx.outlineDepthThreshold);
    ctx.outlineNormalThreshold = JsonUtil::GetOr<float>(j, "outlineNormalThresh", ctx.outlineNormalThreshold);
    ctx.outlineColor         = JsonUtil::GetOr<XMFLOAT3>(j, "outlineColor", ctx.outlineColor);
    ctx.rimEnabled           = JsonUtil::GetOr<bool>(j, "rimEnabled", ctx.rimEnabled);
    ctx.rimOffsetPx          = JsonUtil::GetOr<float>(j, "rimOffsetPx", ctx.rimOffsetPx);
    ctx.rimDepthThreshold    = JsonUtil::GetOr<float>(j, "rimDepthThresh", ctx.rimDepthThreshold);
    ctx.rimIntensity         = JsonUtil::GetOr<float>(j, "rimIntensity", ctx.rimIntensity);
    ctx.rimColor             = JsonUtil::GetOr<XMFLOAT3>(j, "rimColor", ctx.rimColor);
    ctx.bloomThreshold       = JsonUtil::GetOr<float>(j, "bloomThreshold", ctx.bloomThreshold);
    ctx.bloomIntensity       = JsonUtil::GetOr<float>(j, "bloomIntensity", ctx.bloomIntensity);
    ctx.diffusionIntensity   = JsonUtil::GetOr<float>(j, "diffusionIntensity", ctx.diffusionIntensity);
    ctx.fogEnabled           = JsonUtil::GetOr<bool>(j, "fogEnabled", ctx.fogEnabled);
    ctx.fogDensity           = JsonUtil::GetOr<float>(j, "fogDensity", ctx.fogDensity);
    ctx.fogScattering        = JsonUtil::GetOr<float>(j, "fogScattering", ctx.fogScattering);
    ctx.fogAnisotropy        = JsonUtil::GetOr<float>(j, "fogAnisotropy", ctx.fogAnisotropy);
    ctx.fogHeightFalloff     = JsonUtil::GetOr<float>(j, "fogHeightFalloff", ctx.fogHeightFalloff);
    ctx.fogBaseHeight        = JsonUtil::GetOr<float>(j, "fogBaseHeight", ctx.fogBaseHeight);
    ctx.fogMaxDistance       = JsonUtil::GetOr<float>(j, "fogMaxDistance", ctx.fogMaxDistance);
    ctx.fogSteps             = JsonUtil::GetOr<int>(j, "fogSteps", ctx.fogSteps);
    ctx.fogColor             = JsonUtil::GetOr<XMFLOAT3>(j, "fogColor", ctx.fogColor);
    ctx.gradeContrast        = JsonUtil::GetOr<float>(j, "gradeContrast", ctx.gradeContrast);
    ctx.gradeSaturation      = JsonUtil::GetOr<float>(j, "gradeSaturation", ctx.gradeSaturation);
    ctx.gradeTint            = JsonUtil::GetOr<XMFLOAT3>(j, "gradeTint", ctx.gradeTint);
    ctx.vignetteIntensity    = JsonUtil::GetOr<float>(j, "vignetteIntensity", ctx.vignetteIntensity);
    ctx.chromaticAberration  = JsonUtil::GetOr<float>(j, "chromaticAberration", ctx.chromaticAberration);
    ctx.smaaEnabled          = JsonUtil::GetOr<bool>(j, "smaaEnabled", ctx.smaaEnabled);
    ctx.smaaThreshold        = JsonUtil::GetOr<float>(j, "smaaThreshold", ctx.smaaThreshold);
    ctx.smaaMaxSearchSteps   = JsonUtil::GetOr<int>(j, "smaaMaxSearchSteps", ctx.smaaMaxSearchSteps);
}

void UpdateCurrentSceneTracking(const std::filesystem::path& filePath, EditorState& state) {
    state.currentScenePath = JsonUtil::PathToUtf8(filePath);
    std::string fn = JsonUtil::PathToUtf8(filePath.filename());
    const std::string suffix = ".scene.json";
    if (fn.size() > suffix.size() && fn.ends_with(suffix)) {
        fn.erase(fn.size() - suffix.size());
    }
    if (!fn.empty()) {
        state.currentSceneName = fn;
    }

    state.currentSceneGuid.clear();
    if (state.assetDb) {
        state.assetDb->Refresh();
        std::error_code ec;
        const auto rel = std::filesystem::relative(filePath, state.assetDb->GetAssetsRoot(), ec);
        if (!ec) {
            if (const auto* rec = state.assetDb->FindByRelativePath(rel)) {
                state.currentSceneGuid = rec->guid;
            }
        }
    }
    SceneSerializer::SaveEditorSettings("editor_settings.json", state);
}

} // namespace

nlohmann::json SceneSerializer::BuildSceneJson(
    const Scene& scene,
    const RenderContext& ctx,
    const PipelinePasses& passes,
    const EditorState& state,
    bool forUndoSnapshot
) {
    nlohmann::json root;
    root["version"] = 1;

    nlohmann::json editorJson{
        { "lightYaw",   state.lightYaw },
        { "lightPitch", state.lightPitch },
        { "floorId",    state.floorId },
        { "mainObjId",  state.mainObjId },
        { "sunId",      state.sunId },
    };
    if (!forUndoSnapshot) {
        editorJson["cameraTarget"]   = state.cameraTarget;
        editorJson["cameraYaw"]      = state.cameraYaw;
        editorJson["cameraPitch"]    = state.cameraPitch;
        editorJson["cameraDistance"] = state.cameraDistance;
    }
    root["editor"] = std::move(editorJson);

    root["renderSettings"] = SerializeRenderSettings(ctx, passes);

    nlohmann::json entitiesJson = nlohmann::json::array();
    for (EntityId id : scene.GetEntities()) {
        nlohmann::json ent;
        ent["id"] = id;

        if (const auto* h = scene.GetHierarchy(id)) {
            ent["hierarchy"] = nlohmann::json{
                { "name",   h->name },
                { "active", h->active },
                { "parent", h->parent },
            };
        }

        if (const auto* tr = scene.GetTransform(id)) {
            ent["transform"] = nlohmann::json{
                { "position",         tr->position },
                { "rotationEulerDeg", tr->rotationEulerDeg },
                { "scale",            tr->scale },
            };
        }

        if (const auto* mr = scene.GetMeshRenderer(id)) {
            nlohmann::json mrJson{
                { "meshSource",         static_cast<uint32_t>(mr->meshSource) },
                { "modelGuid",          mr->modelGuid },
                { "modelMeshIndex",     mr->modelMeshIndex },
                { "animatorEntity",     mr->animatorEntity },
                { "overrideAlbedoGuid", mr->overrideAlbedoGuid },
                { "albedo",             mr->albedo },
                { "metallic",           mr->metallic },
                { "roughness",          mr->roughness },
                { "materialId",         mr->materialId },
                { "lightingId",         mr->lightingId },
                { "outlineMask",        mr->outlineMask },
                { "useChecker",         mr->useChecker },
                { "useTextures",        mr->useTextures },
                { "castShadow",         mr->castShadow },
            };

            nlohmann::json matsJson = nlohmann::json::array();
            for (const auto& mat : mr->materials) {
                if (mat) {
                    matsJson.push_back(mat->ToJson());
                }
            }
            mrJson["materials"] = std::move(matsJson);
            ent["meshRenderer"] = std::move(mrJson);
        }

        if (const auto* lc = scene.GetLight(id)) {
            ent["light"] = nlohmann::json{
                { "type",           static_cast<uint32_t>(lc->type) },
                { "color",          lc->color },
                { "intensity",      lc->intensity },
                { "range",          lc->range },
                { "innerDeg",       lc->innerDeg },
                { "outerDeg",       lc->outerDeg },
                { "shadowIndex",    lc->shadowIndex },
                { "lightingMask",   lc->lightingMask },
                { "areaSize",       lc->areaSize },
                { "secondaryColor", lc->secondaryColor },
                { "cookieMode",     lc->cookieMode },
                { "cookieTexGuid",  lc->cookieTexGuid },
            };
        }

        if (const auto* anim = scene.GetAnimator(id)) {
            nlohmann::json animJson{
                { "modelGuid",      anim->modelAsset ? anim->modelAsset->guid : std::string("") },
                { "extraAnimGuids", anim->extraAnimGuids },
                { "clipIndex",      anim->clipIndex },
                { "speed",          anim->speed },
                { "playing",        anim->playing },
                { "loop",           anim->loop },
                { "bindPose",       anim->bindPose },
            };
            if (!forUndoSnapshot) {
                animJson["currentTime"] = anim->currentTime;
            }
            ent["animator"] = std::move(animJson);
        }

        entitiesJson.push_back(std::move(ent));
    }

    root["entities"] = std::move(entitiesJson);
    return root;
}

bool SceneSerializer::SaveScene(
    const std::filesystem::path& filePath,
    const Scene& scene,
    const RenderContext& ctx,
    const PipelinePasses& passes,
    EditorState& state,
    std::string& outError
) {
    const nlohmann::json root = BuildSceneJson(scene, ctx, passes, state, false);
    if (!JsonUtil::SaveToFile(filePath, root)) {
        outError = "Failed to write scene JSON file.";
        return false;
    }
    UpdateCurrentSceneTracking(filePath, state);
    state.markSavedSnapshot = true;
    outError.clear();
    return true;
}

bool SceneSerializer::LoadScene(
    const std::filesystem::path& filePath,
    Scene& scene,
    RenderContext& ctx,
    const PipelinePasses& passes,
    EditorState& state,
    std::string& outError
) {
    nlohmann::json root;
    if (!JsonUtil::LoadFromFile(filePath, root) || !root.is_object()) {
        outError = "Failed to load or parse scene JSON.";
        return false;
    }

    if (!ApplySceneJson(root, scene, ctx, passes, state, false)) {
        outError = "Invalid scene JSON: missing 'entities'.";
        return false;
    }

    UpdateCurrentSceneTracking(filePath, state);
    state.resetUndoHistory = true;
    outError.clear();
    return true;
}

bool SceneSerializer::ApplySceneJson(
    const nlohmann::json& root,
    Scene& scene,
    RenderContext& ctx,
    const PipelinePasses& passes,
    EditorState& state,
    bool isUndoRedo
) {
    if (!root.is_object() || !root.contains("entities") || !root["entities"].is_array()) {
        return false;
    }

    const EntityId prevSelected = state.selectedEntity;
    scene.Clear();
    std::unordered_map<EntityId, EntityId> idMap;
    struct PendingParent {
        EntityId childNewId;
        EntityId parentOldId;
    };
    std::vector<PendingParent> pendingParents;

    for (const auto& ent : root["entities"]) {
        const EntityId oldId = JsonUtil::GetOr<EntityId>(ent, "id", kInvalidEntity);

        std::string name = "Entity";
        bool active = true;
        EntityId parentOldId = kInvalidEntity;
        if (ent.contains("hierarchy")) {
            const auto& h = ent["hierarchy"];
            name        = JsonUtil::GetOr<std::string>(h, "name", "Entity");
            active      = JsonUtil::GetOr<bool>(h, "active", true);
            parentOldId = JsonUtil::GetOr<EntityId>(h, "parent", kInvalidEntity);
        }

        const EntityId newId = scene.CreateEntity(name);
        if (auto* newH = scene.GetHierarchy(newId)) {
            newH->active = active;
        }
        if (oldId != kInvalidEntity) {
            idMap[oldId] = newId;
        }
        if (parentOldId != kInvalidEntity) {
            pendingParents.push_back({ newId, parentOldId });
        }

        if (ent.contains("transform")) {
            const auto& t = ent["transform"];
            scene.SetPosition(newId, JsonUtil::GetOr<XMFLOAT3>(t, "position", { 0.0f, 0.0f, 0.0f }));
            scene.SetRotationEulerDeg(newId, JsonUtil::GetOr<XMFLOAT3>(t, "rotationEulerDeg", { 0.0f, 0.0f, 0.0f }));
            scene.SetScale(newId, JsonUtil::GetOr<XMFLOAT3>(t, "scale", { 1.0f, 1.0f, 1.0f }));
        }

        if (ent.contains("meshRenderer")) {
            const auto& mrJ = ent["meshRenderer"];
            MeshRendererComponent mr{};
            mr.meshSource         = static_cast<MeshSourceType>(JsonUtil::GetOr<uint32_t>(mrJ, "meshSource", 0));
            mr.modelGuid          = JsonUtil::GetOr<std::string>(mrJ, "modelGuid", "");
            mr.modelMeshIndex     = JsonUtil::GetOr<int32_t>(mrJ, "modelMeshIndex", -1);
            mr.overrideAlbedoGuid = JsonUtil::GetOr<std::string>(mrJ, "overrideAlbedoGuid", "");
            mr.albedo             = JsonUtil::GetOr<XMFLOAT3>(mrJ, "albedo", mr.albedo);
            mr.metallic           = JsonUtil::GetOr<float>(mrJ, "metallic", mr.metallic);
            mr.roughness          = JsonUtil::GetOr<float>(mrJ, "roughness", mr.roughness);
            mr.materialId         = JsonUtil::GetOr<uint32_t>(mrJ, "materialId", mr.materialId);
            mr.lightingId         = JsonUtil::GetOr<uint32_t>(mrJ, "lightingId", mr.lightingId);
            mr.outlineMask        = JsonUtil::GetOr<uint32_t>(mrJ, "outlineMask", mr.outlineMask);
            mr.useChecker         = JsonUtil::GetOr<bool>(mrJ, "useChecker", mr.useChecker);
            mr.useTextures        = JsonUtil::GetOr<bool>(mrJ, "useTextures", mr.useTextures);
            mr.castShadow         = JsonUtil::GetOr<bool>(mrJ, "castShadow", mr.castShadow);

            switch (mr.meshSource) {
            case MeshSourceType::Sphere:      mr.mesh = state.sphereMesh;   break;
            case MeshSourceType::Plane:       mr.mesh = state.planeMesh;    break;
            case MeshSourceType::Cube:        mr.mesh = state.cubeMesh;     break;
            case MeshSourceType::Tetrahedron: mr.mesh = state.tetraMesh;    break;
            case MeshSourceType::Capsule:     mr.mesh = state.capsuleMesh;  break;
            case MeshSourceType::Cylinder:    mr.mesh = state.cylinderMesh; break;
            case MeshSourceType::Cone:        mr.mesh = state.coneMesh;     break;
            case MeshSourceType::Torus:       mr.mesh = state.torusMesh;    break;
            case MeshSourceType::ModelMesh:
                if (state.assetDb && !mr.modelGuid.empty()) {
                    std::string modelErr;
                    auto asset = state.assetDb->LoadModelAssetByGuid(mr.modelGuid, modelErr);
                    if (asset && mr.modelMeshIndex >= 0 && static_cast<size_t>(mr.modelMeshIndex) < asset->meshes.size()) {
                        mr.modelAsset = asset;
                        mr.mesh       = &asset->meshes[static_cast<size_t>(mr.modelMeshIndex)];
                        for (const auto& srcMat : mr.mesh->GetMaterials()) {
                            mr.materials.push_back(Material::FromModelMaterial(srcMat));
                        }
                    }
                }
                break;
            default:
                break;
            }

            if (state.assetDb && !mr.overrideAlbedoGuid.empty()) {
                mr.overrideAlbedoSrv = state.assetDb->LoadTextureByGuid(mr.overrideAlbedoGuid, true);
            }

            if (mrJ.contains("materials") && mrJ["materials"].is_array()) {
                const auto& matsArr = mrJ["materials"];
                for (size_t i = 0; i < matsArr.size(); ++i) {
                    if (i >= mr.materials.size()) {
                        mr.materials.push_back(std::make_shared<Material>());
                    }
                    if (mr.materials[i]) {
                        mr.materials[i]->FromJson(matsArr[i], state.assetDb);
                    }
                }
            }

            scene.AddMeshRenderer(newId, std::move(mr));
        }

        if (ent.contains("light")) {
            const auto& lcJ = ent["light"];
            LightComponent lc{};
            lc.type         = static_cast<LightType>(JsonUtil::GetOr<uint32_t>(lcJ, "type", 1));
            lc.color        = JsonUtil::GetOr<XMFLOAT3>(lcJ, "color", lc.color);
            lc.intensity    = JsonUtil::GetOr<float>(lcJ, "intensity", lc.intensity);
            lc.range        = JsonUtil::GetOr<float>(lcJ, "range", lc.range);
            lc.innerDeg     = JsonUtil::GetOr<float>(lcJ, "innerDeg", lc.innerDeg);
            lc.outerDeg     = JsonUtil::GetOr<float>(lcJ, "outerDeg", lc.outerDeg);
            lc.shadowIndex    = JsonUtil::GetOr<int32_t>(lcJ, "shadowIndex", lc.shadowIndex);
            lc.lightingMask   = JsonUtil::GetOr<uint32_t>(lcJ, "lightingMask", lc.lightingMask);
            lc.areaSize       = JsonUtil::GetOr<XMFLOAT2>(lcJ, "areaSize", lc.areaSize);
            lc.secondaryColor = JsonUtil::GetOr<XMFLOAT3>(lcJ, "secondaryColor", lc.secondaryColor);
            lc.cookieMode     = JsonUtil::GetOr<int32_t>(lcJ, "cookieMode", lc.cookieMode);
            lc.cookieTexGuid  = JsonUtil::GetOr<std::string>(lcJ, "cookieTexGuid", "");
            if (state.assetDb && !lc.cookieTexGuid.empty()) {
                lc.cookieSrv = state.assetDb->LoadTextureByGuid(lc.cookieTexGuid, true);
            }
            scene.AddLight(newId, lc);
        }

        if (ent.contains("animator")) {
            const auto& aJ = ent["animator"];
            const std::string modelGuid = JsonUtil::GetOr<std::string>(aJ, "modelGuid", "");
            if (state.assetDb && !modelGuid.empty()) {
                std::string err;
                if (auto asset = state.assetDb->LoadModelAssetByGuid(modelGuid, err)) {
                    AnimatorComponent anim{};
                    anim.modelAsset  = asset;
                    anim.clipIndex   = JsonUtil::GetOr<int32_t>(aJ, "clipIndex", 0);
                    anim.currentTime = JsonUtil::GetOr<float>(aJ, "currentTime", 0.0f);
                    anim.speed       = JsonUtil::GetOr<float>(aJ, "speed", 1.0f);
                    anim.playing     = JsonUtil::GetOr<bool>(aJ, "playing", true);
                    anim.loop        = JsonUtil::GetOr<bool>(aJ, "loop", true);
                    anim.bindPose    = JsonUtil::GetOr<bool>(aJ, "bindPose", false);
                    if (aJ.contains("extraAnimGuids") && aJ["extraAnimGuids"].is_array()) {
                        for (const auto& g : aJ["extraAnimGuids"]) {
                            const std::string animGuid = g.get<std::string>();
                            std::vector<AnimationClip> extra;
                            std::string animErr;
                            if (state.assetDb->LoadAnimationClipsByGuid(animGuid, extra, animErr)) {
                                anim.extraAnimGuids.push_back(animGuid);
                                for (auto& c : extra) {
                                    anim.extraClips.push_back(std::move(c));
                                }
                            }
                        }
                    }
                    scene.AddAnimator(newId, std::move(anim));
                }
            }
        }
    }

    // animatorEntity を新 EntityId へリマップ
    for (const auto& ent : root["entities"]) {
        const EntityId oldId = JsonUtil::GetOr<EntityId>(ent, "id", kInvalidEntity);
        if (auto it = idMap.find(oldId); it != idMap.end() && ent.contains("meshRenderer")) {
            const EntityId oldAnimId = JsonUtil::GetOr<EntityId>(ent["meshRenderer"], "animatorEntity", kInvalidEntity);
            if (oldAnimId != kInvalidEntity) {
                if (auto ait = idMap.find(oldAnimId); ait != idMap.end()) {
                    if (auto* mr = scene.GetMeshRenderer(it->second)) {
                        mr->animatorEntity = ait->second;
                    }
                }
            }
        }
    }

    for (const auto& pp : pendingParents) {
        if (auto it = idMap.find(pp.parentOldId); it != idMap.end()) {
            scene.SetParent(pp.childNewId, it->second);
        }
    }

    if (root.contains("editor")) {
        const auto& ed = root["editor"];
        if (!isUndoRedo) {
            state.cameraTarget   = JsonUtil::GetOr<XMFLOAT3>(ed, "cameraTarget", state.cameraTarget);
            state.cameraYaw      = JsonUtil::GetOr<float>(ed, "cameraYaw", state.cameraYaw);
            state.cameraPitch    = JsonUtil::GetOr<float>(ed, "cameraPitch", state.cameraPitch);
            state.cameraDistance = JsonUtil::GetOr<float>(ed, "cameraDistance", state.cameraDistance);
        }
        state.lightYaw       = JsonUtil::GetOr<float>(ed, "lightYaw", state.lightYaw);
        state.lightPitch     = JsonUtil::GetOr<float>(ed, "lightPitch", state.lightPitch);

        auto remap = [&](EntityId oldId) -> EntityId {
            auto it = idMap.find(oldId);
            return (it != idMap.end()) ? it->second : kInvalidEntity;
        };
        state.floorId        = remap(JsonUtil::GetOr<EntityId>(ed, "floorId", kInvalidEntity));
        state.mainObjId      = remap(JsonUtil::GetOr<EntityId>(ed, "mainObjId", kInvalidEntity));
        state.sunId          = remap(JsonUtil::GetOr<EntityId>(ed, "sunId", kInvalidEntity));
        if (isUndoRedo) {
            const EntityId mappedSel = remap(prevSelected);
            state.selectedEntity = (mappedSel != kInvalidEntity)
                ? mappedSel
                : ((state.mainObjId != kInvalidEntity) ? state.mainObjId : state.floorId);
        } else {
            state.selectedEntity = (state.mainObjId != kInvalidEntity) ? state.mainObjId : state.floorId;
        }
    }

    if (root.contains("renderSettings")) {
        DeserializeRenderSettings(root["renderSettings"], ctx, passes);
    }

    scene.UpdateTransforms();
    scene.UpdateAnimations(0.0f);
    return true;
}

bool SceneSerializer::SaveEditorSettings(
    const std::filesystem::path& settingsPath,
    const EditorState& state
) {
    nlohmann::json j{
        { "version",       1 },
        { "lastSceneGuid", state.currentSceneGuid },
        { "lastScenePath", state.currentScenePath },
    };
    return JsonUtil::SaveToFile(settingsPath, j);
}

bool SceneSerializer::LoadLastSceneOnStartup(
    const std::filesystem::path& settingsPath,
    Scene& scene,
    RenderContext& ctx,
    const PipelinePasses& passes,
    EditorState& state
) {
    nlohmann::json j;
    if (!JsonUtil::LoadFromFile(settingsPath, j) || !j.is_object()) {
        return false;
    }

    const std::string lastGuid = JsonUtil::GetOr<std::string>(j, "lastSceneGuid", "");
    const std::string lastPath = JsonUtil::GetOr<std::string>(j, "lastScenePath", "");

    std::filesystem::path targetPath;
    if (state.assetDb && !lastGuid.empty()) {
        targetPath = state.assetDb->ResolvePath(lastGuid);
    }
    if ((targetPath.empty() || !std::filesystem::exists(targetPath)) && !lastPath.empty()) {
        targetPath = JsonUtil::Utf8ToPath(lastPath);
    }
    if (targetPath.empty() || !std::filesystem::exists(targetPath)) {
        return false;
    }

    std::string err;
    if (LoadScene(targetPath, scene, ctx, passes, state, err)) {
        state.presetStatus = "Restored: " + JsonUtil::PathToUtf8(targetPath.filename());
        return true;
    }
    return false;
}
