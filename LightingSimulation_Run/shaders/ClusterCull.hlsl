struct LightData {
    float3 position;
    uint   type;         // 0: Directional, 1: Point, 2: Spot, 3: AreaRect, 4: Tube, 5: Hemisphere, 6: Projector, 7: AreaDisk, 8: AreaSphere, 9: AreaRing, 10: IES
    float3 direction;
    float  range;
    float3 color;
    float  intensity;
    float  innerCos;
    float  outerCos;
    int    shadowIndex;
    uint   lightingMask;
    float3 right;
    float  sizeX;
    float3 up;
    float  sizeY;
    float3 secondaryColor;
    int    cookieIndex;
};

struct ClusterAABB {
    float4 minBounds;
    float4 maxBounds;
};

cbuffer ClusterCB : register(b0) {
    float4x4 gView;
    float4x4 gInvProj;
    float    gNearZ;
    float    gFarZ;
    uint     gLightCount;
    uint     gPad;
};

static const uint CLUSTER_X = 16u;
static const uint CLUSTER_Y = 9u;
static const uint CLUSTER_Z = 24u;
static const uint MAX_LIGHTS_PER_CLUSTER = 64u;
static const uint MAX_LIGHT_INDICES = CLUSTER_X * CLUSTER_Y * CLUSTER_Z * MAX_LIGHTS_PER_CLUSTER;

StructuredBuffer<LightData>   gLights         : register(t0);
RWStructuredBuffer<ClusterAABB> gClusterAABBs : register(u0);
RWStructuredBuffer<uint2>       gClusterGrid  : register(u1); // x: offset, y: count
RWStructuredBuffer<uint>        gLightIndices : register(u2);
RWStructuredBuffer<uint>        gGlobalCount  : register(u3); // [0]: atomic counter

float3 ScreenToViewFar(float2 ndc) {
    float4 clip = float4(ndc, 1.0, 1.0);
    float4 view = mul(gInvProj, clip);
    return view.xyz / view.w;
}

float3 RayToZPlane(float3 rayDirView, float targetZ) {
    return rayDirView * (targetZ / max(rayDirView.z, 1e-4));
}

[numthreads(16, 9, 1)]
void CSBuildClusters(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= CLUSTER_X || tid.y >= CLUSTER_Y || tid.z >= CLUSTER_Z) {
        return;
    }

    float2 uvMin = float2(tid.x, tid.y) / float2(CLUSTER_X, CLUSTER_Y);
    float2 uvMax = float2(tid.x + 1u, tid.y + 1u) / float2(CLUSTER_X, CLUSTER_Y);

    float2 ndcMin = uvMin * float2(2.0, -2.0) + float2(-1.0, 1.0);
    float2 ndcMax = uvMax * float2(2.0, -2.0) + float2(-1.0, 1.0);

    float3 r00 = ScreenToViewFar(float2(ndcMin.x, ndcMin.y));
    float3 r10 = ScreenToViewFar(float2(ndcMax.x, ndcMin.y));
    float3 r01 = ScreenToViewFar(float2(ndcMin.x, ndcMax.y));
    float3 r11 = ScreenToViewFar(float2(ndcMax.x, ndcMax.y));

    float zRatio = max(gFarZ / max(gNearZ, 1e-4), 1.001);
    float nearZ  = gNearZ * pow(zRatio, float(tid.z) / float(CLUSTER_Z));
    float farZ   = gNearZ * pow(zRatio, float(tid.z + 1u) / float(CLUSTER_Z));

    float3 p[8];
    p[0] = RayToZPlane(r00, nearZ);
    p[1] = RayToZPlane(r10, nearZ);
    p[2] = RayToZPlane(r01, nearZ);
    p[3] = RayToZPlane(r11, nearZ);
    p[4] = RayToZPlane(r00, farZ);
    p[5] = RayToZPlane(r10, farZ);
    p[6] = RayToZPlane(r01, farZ);
    p[7] = RayToZPlane(r11, farZ);

    float3 minB = p[0];
    float3 maxB = p[0];
    [unroll]
    for (int i = 1; i < 8; ++i) {
        minB = min(minB, p[i]);
        maxB = max(maxB, p[i]);
    }

    uint clusterIdx = (tid.z * CLUSTER_Y + tid.y) * CLUSTER_X + tid.x;
    ClusterAABB box;
    box.minBounds = float4(minB, 0.0);
    box.maxBounds = float4(maxB, 0.0);
    gClusterAABBs[clusterIdx] = box;
}

bool SphereIntersectsAABB(float3 center, float radius, float3 aabbMin, float3 aabbMax) {
    float3 closest = clamp(center, aabbMin, aabbMax);
    float3 d       = center - closest;
    return dot(d, d) <= (radius * radius);
}

[numthreads(64, 1, 1)]
void CSCullLights(uint3 tid : SV_DispatchThreadID) {
    uint clusterIdx = tid.x;
    uint totalClusters = CLUSTER_X * CLUSTER_Y * CLUSTER_Z;
    if (clusterIdx >= totalClusters) {
        return;
    }

    ClusterAABB box = gClusterAABBs[clusterIdx];
    float3 aabbMin = box.minBounds.xyz;
    float3 aabbMax = box.maxBounds.xyz;

    uint localIndices[MAX_LIGHTS_PER_CLUSTER];
    uint visibleCount = 0u;

    uint lightCount = min(gLightCount, 256u);
    for (uint i = 0u; i < lightCount; ++i) {
        LightData l = gLights[i];
        if (l.intensity <= 0.0) {
            continue;
        }

        bool hits = false;
        if (l.type == 0u || l.type == 5u) {
            // Directional / Hemisphere は全クラスターに影響
            hits = true;
        } else {
            float3 centerV = mul(gView, float4(l.position, 1.0)).xyz;
            float  rad     = max(l.range, 0.05);
            if (l.type == 3u || l.type == 4u || l.type == 7u || l.type == 9u) {
                rad += max(l.sizeX, l.sizeY) * 0.5;
            }
            hits = SphereIntersectsAABB(centerV, rad, aabbMin, aabbMax);
        }

        if (hits && visibleCount < MAX_LIGHTS_PER_CLUSTER) {
            localIndices[visibleCount++] = i;
        }
    }

    uint offset = 0u;
    if (visibleCount > 0u) {
        InterlockedAdd(gGlobalCount[0], visibleCount, offset);
        if (offset + visibleCount > MAX_LIGHT_INDICES) {
            visibleCount = (offset < MAX_LIGHT_INDICES) ? (MAX_LIGHT_INDICES - offset) : 0u;
        }
        for (uint k = 0u; k < visibleCount; ++k) {
            gLightIndices[offset + k] = localIndices[k];
        }
    }

    gClusterGrid[clusterIdx] = uint2(offset, visibleCount);
}
