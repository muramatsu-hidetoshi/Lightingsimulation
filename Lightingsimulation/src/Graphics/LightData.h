#pragma once

#include <DirectXMath.h>
#include <cstdint>

enum class LightType : uint32_t {
    Directional = 0,
    Point       = 1,
    Spot        = 2,
};

/// GPU の StructuredBuffer<LightData> と 1:1 対応する統一ライト構造体 (64 bytes)。
struct alignas(16) LightData {
    DirectX::XMFLOAT3 position{ 0.0f, 2.0f, 0.0f };
    uint32_t          type = static_cast<uint32_t>(LightType::Directional);

    DirectX::XMFLOAT3 direction{ 0.577f, -0.577f, 0.577f };
    float             range = 10.0f;

    DirectX::XMFLOAT3 color{ 1.0f, 0.98f, 0.95f };
    float             intensity = 2.5f;

    float    innerCos     = 0.9f;  // Spot 内側コサイン
    float    outerCos     = 0.75f; // Spot 外側コサイン
    int32_t  shadowIndex  = -1;    // 0以上ならシャドウマップ参照、-1なら影なし
    uint32_t lightingMask = 0;     // 0なら全 LightingID 対象、将来フィルタ用
};

static_assert(sizeof(LightData) == 64, "LightData size must match HLSL StructuredBuffer stride (64 bytes).");
