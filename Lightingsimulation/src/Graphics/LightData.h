#pragma once

#include <DirectXMath.h>
#include <cstdint>

enum class LightType : uint32_t {
    Directional = 0,
    Point       = 1,
    Spot        = 2,
    AreaRect    = 3,
    Tube        = 4,
    Hemisphere  = 5,
    Projector   = 6,
    AreaDisk    = 7,
    AreaSphere  = 8,
    AreaRing    = 9,
    IES         = 10,
};

/// GPU の StructuredBuffer<LightData> と 1:1 対応する統一ライト構造体 (112 bytes)。
struct alignas(16) LightData {
    DirectX::XMFLOAT3 position{ 0.0f, 2.0f, 0.0f };
    uint32_t          type = static_cast<uint32_t>(LightType::Directional);

    DirectX::XMFLOAT3 direction{ 0.577f, -0.577f, 0.577f };
    float             range = 10.0f;

    DirectX::XMFLOAT3 color{ 1.0f, 0.98f, 0.95f };
    float             intensity = 2.5f;

    float    innerCos     = 0.9f;  // Spot/Projector 内側コサイン
    float    outerCos     = 0.75f; // Spot/Projector 外側コサイン
    int32_t  shadowIndex  = -1;    // 0以上ならシャドウマップ参照、-1なら影なし
    uint32_t lightingMask = 0;     // 0なら全 LightingID 対象

    DirectX::XMFLOAT3 right{ 1.0f, 0.0f, 0.0f }; // Area/Tube/Projector ローカル X 軸
    float             sizeX = 1.5f;              // Area: 幅, Tube: 長さ

    DirectX::XMFLOAT3 up{ 0.0f, 1.0f, 0.0f };    // Area/Projector ローカル Y 軸
    float             sizeY = 1.0f;              // Area: 高さ, Tube: 半径

    DirectX::XMFLOAT3 secondaryColor{ 0.22f, 0.18f, 0.15f }; // Hemisphere 地面色
    int32_t           cookieIndex = -1;                      // Projector: -1=無, -2..-4=内蔵, 0..3=テクスチャ
};

static_assert(sizeof(LightData) == 112, "LightData size must match HLSL StructuredBuffer stride (112 bytes).");
