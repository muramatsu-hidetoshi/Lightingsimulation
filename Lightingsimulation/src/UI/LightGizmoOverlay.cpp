#include "LightGizmoOverlay.h"
#include "../Graphics/RenderContext.h"
#include "../Scene/Scene.h"
#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace {

bool ProjectPoint(
    const XMVECTOR& worldPos,
    const XMMATRIX& viewProj,
    float width,
    float height,
    ImVec2& outScreen
) {
    const XMVECTOR clip = XMVector4Transform(XMVectorSetW(worldPos, 1.0f), viewProj);
    const float w = XMVectorGetW(clip);
    if (w <= 0.05f) {
        return false;
    }
    const float ndcX = XMVectorGetX(clip) / w;
    const float ndcY = XMVectorGetY(clip) / w;
    outScreen.x = (ndcX * 0.5f + 0.5f) * width;
    outScreen.y = (-ndcY * 0.5f + 0.5f) * height;
    return true;
}

void DrawLine3D(
    ImDrawList* dl,
    const XMVECTOR& a,
    const XMVECTOR& b,
    const XMMATRIX& viewProj,
    float width,
    float height,
    ImU32 color,
    float thickness = 1.5f
) {
    ImVec2 sa{}, sb{};
    if (ProjectPoint(a, viewProj, width, height, sa) &&
        ProjectPoint(b, viewProj, width, height, sb)) {
        dl->AddLine(sa, sb, color, thickness);
    }
}

void DrawCircle3D(
    ImDrawList* dl,
    const XMVECTOR& center,
    const XMVECTOR& axisU,
    const XMVECTOR& axisV,
    float radius,
    int segments,
    const XMMATRIX& viewProj,
    float width,
    float height,
    ImU32 color,
    float thickness = 1.5f
) {
    for (int i = 0; i < segments; ++i) {
        const float a0 = (static_cast<float>(i) / static_cast<float>(segments)) * XM_2PI;
        const float a1 = (static_cast<float>(i + 1) / static_cast<float>(segments)) * XM_2PI;
        const XMVECTOR p0 = center + (axisU * std::cos(a0) + axisV * std::sin(a0)) * radius;
        const XMVECTOR p1 = center + (axisU * std::cos(a1) + axisV * std::sin(a1)) * radius;
        DrawLine3D(dl, p0, p1, viewProj, width, height, color, thickness);
    }
}

ImU32 ToImU32(const XMFLOAT3& c, uint8_t alpha = 255) {
    const uint8_t r = static_cast<uint8_t>(std::clamp(c.x, 0.0f, 1.0f) * 255.0f);
    const uint8_t g = static_cast<uint8_t>(std::clamp(c.y, 0.0f, 1.0f) * 255.0f);
    const uint8_t b = static_cast<uint8_t>(std::clamp(c.z, 0.0f, 1.0f) * 255.0f);
    return IM_COL32(r, g, b, alpha);
}

} // namespace

bool LightGizmoOverlay::Draw(
    const Scene& scene,
    const RenderContext& ctx,
    EditorState& state,
    const ImGuiIO& io
) {
    if (!state.showLightGizmos || ctx.width == 0 || ctx.height == 0) {
        return false;
    }

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    if (!dl) {
        return false;
    }

    const float w = static_cast<float>(ctx.width);
    const float h = static_cast<float>(ctx.height);
    const XMMATRIX viewProj = XMLoadFloat4x4(&ctx.viewProj);

    EntityId clickedLight = kInvalidEntity;
    float    bestDistSq   = 15.0f * 15.0f;
    const bool checkClick = !io.WantCaptureMouse && !ImGuizmo::IsOver() && !ImGuizmo::IsUsing() &&
                            ImGui::IsMouseClicked(ImGuiMouseButton_Left);

    for (EntityId id : scene.GetEntities()) {
        if (!scene.IsActiveInHierarchy(id)) {
            continue;
        }
        const auto* lc = scene.GetLight(id);
        const auto* tr = scene.GetTransform(id);
        if (!lc || !tr) {
            continue;
        }

        const XMMATRIX world   = XMLoadFloat4x4(&tr->worldMatrix);
        const XMVECTOR pos     = XMVectorSet(tr->worldMatrix._41, tr->worldMatrix._42, tr->worldMatrix._43, 1.0f);
        const XMVECTOR right   = XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(1.0f, 0.0f, 0.0f, 0.0f), world));
        const XMVECTOR up      = XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f), world));
        const XMVECTOR forward = XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f), world));

        const bool  isSelected = (id == state.selectedEntity);
        const ImU32 baseCol    = ToImU32(lc->color, isSelected ? 255 : 210);
        const ImU32 wireCol    = isSelected ? IM_COL32(255, 235, 90, 230) : ToImU32(lc->color, 165);
        const float thick      = isSelected ? 2.0f : 1.3f;

        ImVec2 screenPos{};
        const bool onScreen = ProjectPoint(pos, viewProj, w, h, screenPos);

        if (checkClick && onScreen) {
            const float dx = io.MousePos.x - screenPos.x;
            const float dy = io.MousePos.y - screenPos.y;
            const float d2 = dx * dx + dy * dy;
            if (d2 < bestDistSq) {
                bestDistSq   = d2;
                clickedLight = id;
            }
        }

        switch (lc->type) {
        case LightType::Directional: {
            const XMVECTOR tip = pos + forward * 1.4f;
            DrawLine3D(dl, pos, tip, viewProj, w, h, wireCol, thick);
            DrawCircle3D(dl, pos, right, up, 0.28f, 16, viewProj, w, h, wireCol, thick);
            break;
        }
        case LightType::Point: {
            if (isSelected) {
                const float r = (std::min)(lc->range, 10.0f);
                DrawCircle3D(dl, pos, XMVectorSet(1, 0, 0, 0), XMVectorSet(0, 1, 0, 0), r, 28, viewProj, w, h, wireCol, 1.2f);
                DrawCircle3D(dl, pos, XMVectorSet(1, 0, 0, 0), XMVectorSet(0, 0, 1, 0), r, 28, viewProj, w, h, wireCol, 1.2f);
            } else {
                DrawCircle3D(dl, pos, right, up, 0.22f, 12, viewProj, w, h, wireCol, 1.2f);
            }
            break;
        }
        case LightType::Spot:
        case LightType::Projector: {
            const float len = (std::min)(lc->range * 0.35f, 3.0f);
            const float rad = len * std::tan(XMConvertToRadians((std::min)(lc->outerDeg, 85.0f)));
            const XMVECTOR endCenter = pos + forward * len;
            if (lc->type == LightType::Projector) {
                // 投影範囲の四角錐枠
                const XMVECTOR c0 = endCenter - right * rad + up * rad;
                const XMVECTOR c1 = endCenter + right * rad + up * rad;
                const XMVECTOR c2 = endCenter + right * rad - up * rad;
                const XMVECTOR c3 = endCenter - right * rad - up * rad;
                DrawLine3D(dl, pos, c0, viewProj, w, h, wireCol, thick);
                DrawLine3D(dl, pos, c1, viewProj, w, h, wireCol, thick);
                DrawLine3D(dl, pos, c2, viewProj, w, h, wireCol, thick);
                DrawLine3D(dl, pos, c3, viewProj, w, h, wireCol, thick);
                DrawLine3D(dl, c0, c1, viewProj, w, h, wireCol, thick);
                DrawLine3D(dl, c1, c2, viewProj, w, h, wireCol, thick);
                DrawLine3D(dl, c2, c3, viewProj, w, h, wireCol, thick);
                DrawLine3D(dl, c3, c0, viewProj, w, h, wireCol, thick);
            } else {
                // スポット円錐枠
                DrawCircle3D(dl, endCenter, right, up, rad, 24, viewProj, w, h, wireCol, thick);
                DrawLine3D(dl, pos, endCenter + right * rad, viewProj, w, h, wireCol, thick);
                DrawLine3D(dl, pos, endCenter - right * rad, viewProj, w, h, wireCol, thick);
                DrawLine3D(dl, pos, endCenter + up * rad,    viewProj, w, h, wireCol, thick);
                DrawLine3D(dl, pos, endCenter - up * rad,    viewProj, w, h, wireCol, thick);
            }
            break;
        }
        case LightType::AreaRect: {
            const float hw = lc->areaSize.x * 0.5f;
            const float hh = lc->areaSize.y * 0.5f;
            const XMVECTOR c0 = pos - right * hw + up * hh;
            const XMVECTOR c1 = pos + right * hw + up * hh;
            const XMVECTOR c2 = pos + right * hw - up * hh;
            const XMVECTOR c3 = pos - right * hw - up * hh;
            DrawLine3D(dl, c0, c1, viewProj, w, h, wireCol, thick);
            DrawLine3D(dl, c1, c2, viewProj, w, h, wireCol, thick);
            DrawLine3D(dl, c2, c3, viewProj, w, h, wireCol, thick);
            DrawLine3D(dl, c3, c0, viewProj, w, h, wireCol, thick);
            DrawLine3D(dl, pos, pos + forward * 0.8f, viewProj, w, h, wireCol, thick);
            break;
        }
        case LightType::AreaDisk: {
            const float r = (std::max)(lc->areaSize.x, 0.05f);
            DrawCircle3D(dl, pos, right, up, r, 24, viewProj, w, h, wireCol, thick);
            DrawLine3D(dl, pos, pos + forward * 0.8f, viewProj, w, h, wireCol, thick);
            break;
        }
        case LightType::AreaSphere: {
            const float r = (std::max)(lc->areaSize.x, 0.05f);
            DrawCircle3D(dl, pos, XMVectorSet(1, 0, 0, 0), XMVectorSet(0, 1, 0, 0), r, 20, viewProj, w, h, wireCol, thick);
            DrawCircle3D(dl, pos, XMVectorSet(1, 0, 0, 0), XMVectorSet(0, 0, 1, 0), r, 20, viewProj, w, h, wireCol, thick);
            DrawCircle3D(dl, pos, XMVectorSet(0, 1, 0, 0), XMVectorSet(0, 0, 1, 0), r, 20, viewProj, w, h, wireCol, thick);
            break;
        }
        case LightType::AreaRing: {
            const float outerR = (std::max)(lc->areaSize.x, 0.10f);
            const float innerR = std::clamp(lc->areaSize.y, 0.02f, outerR - 0.02f);
            DrawCircle3D(dl, pos, right, up, outerR, 28, viewProj, w, h, wireCol, thick);
            DrawCircle3D(dl, pos, right, up, innerR, 22, viewProj, w, h, wireCol, thick);
            DrawLine3D(dl, pos, pos + forward * 0.8f, viewProj, w, h, wireCol, thick);
            break;
        }
        case LightType::IES: {
            const float len = (std::min)(lc->range * 0.3f, 2.5f);
            DrawLine3D(dl, pos, pos + forward * len, viewProj, w, h, wireCol, thick);
            DrawCircle3D(dl, pos + forward * (len * 0.5f), right, up, len * 0.35f, 16, viewProj, w, h, wireCol, thick);
            DrawCircle3D(dl, pos + forward * len, right, up, len * 0.65f, 20, viewProj, w, h, wireCol, thick);
            break;
        }
        case LightType::Tube: {
            const float hl = lc->areaSize.x * 0.5f;
            const float r  = (std::max)(lc->areaSize.y, 0.05f);
            const XMVECTOR p0 = pos - right * hl;
            const XMVECTOR p1 = pos + right * hl;
            DrawLine3D(dl, p0, p1, viewProj, w, h, wireCol, thick + 1.0f);
            DrawCircle3D(dl, p0, up, forward, r, 14, viewProj, w, h, wireCol, thick);
            DrawCircle3D(dl, p1, up, forward, r, 14, viewProj, w, h, wireCol, thick);
            break;
        }
        case LightType::Hemisphere: {
            if (onScreen) {
                const ImU32 skyCol    = ToImU32(lc->color, 230);
                const ImU32 groundCol = ToImU32(lc->secondaryColor, 230);
                dl->AddCircleFilled(ImVec2(screenPos.x, screenPos.y - 3.0f), 8.0f, skyCol, 16);
                dl->AddCircleFilled(ImVec2(screenPos.x, screenPos.y + 3.0f), 8.0f, groundCol, 16);
            }
            break;
        }
        default:
            break;
        }

        if (onScreen) {
            dl->AddCircleFilled(screenPos, isSelected ? 7.0f : 5.5f, baseCol, 16);
            dl->AddCircle(screenPos, isSelected ? 8.5f : 6.5f,
                isSelected ? IM_COL32(255, 235, 90, 255) : IM_COL32(20, 20, 20, 220), 16, isSelected ? 2.0f : 1.5f);
        }
    }

    if (clickedLight != kInvalidEntity) {
        state.selectedEntity = clickedLight;
        return true;
    }
    return false;
}
