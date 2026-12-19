Texture2D<float> sceneDepth : register(t0);
RWStructuredBuffer<float> tileDepth : register(u0);
RWByteAddressBuffer drawArguments : register(u1);
RWStructuredBuffer<uint> selection : register(u2);
RWStructuredBuffer<uint> feedback : register(u3);

struct ClusterCandidate {
    float4x4 projection;
    float4 minimum;
    float4 maximum;
    uint firstIndex;
    uint indexCount;
    uint instanceCount;
    uint selectionIndex;
};
StructuredBuffer<ClusterCandidate> candidates : register(t1);

struct HierarchyNode {
    float4 minimum, maximum;
    uint left, right, page, firstIndex, indexCount;
    float error;
    uint2 padding;
};
struct HierarchyParameters {
    float4x4 clip, model;
    float4 viewport;
    uint4 counts; // Node count, page count, node base, request base.
    float scale;
    uint frustum, statsOffset, padding;
};
StructuredBuffer<HierarchyNode> hierarchyNodes : register(t2);
StructuredBuffer<uint> pageReady : register(t3);
StructuredBuffer<HierarchyParameters> hierarchy : register(t4);

cbuffer ClusterView : register(b0) {
    uint2 viewportOrigin;
    uint2 viewportSize;
    uint tilesWide;
    uint candidateCount;
};

static const uint tileSize = 16;
groupshared float depths[256];

[numthreads(16, 16, 1)]
void clusterDepthCS(uint3 group : SV_GroupID, uint3 pixel : SV_DispatchThreadID, uint slot : SV_GroupIndex) {
    depths[slot] = 0;
    if (all(pixel.xy < viewportSize))
        depths[slot] = sceneDepth.Load(int3(viewportOrigin + pixel.xy, 0));
    GroupMemoryBarrierWithGroupSync();
    for (uint stride = 128; stride; stride /= 2) {
        if (slot < stride) depths[slot] = max(depths[slot], depths[slot + stride]);
        GroupMemoryBarrierWithGroupSync();
    }
    if (slot == 0) tileDepth[group.y * tilesWide + group.x] = depths[0];
}

bool clusterOccluded(ClusterCandidate candidate) {
    float2 minimum = float2(2, 2);
    float2 maximum = float2(-2, -2);
    float nearest = 1;
    [unroll]
    for (uint corner = 0; corner < 8; ++corner) {
        const float3 boundCorner = float3((corner & 1) ? candidate.maximum.x : candidate.minimum.x,
                                         (corner & 2) ? candidate.maximum.y : candidate.minimum.y,
                                         (corner & 4) ? candidate.maximum.z : candidate.minimum.z);
        const float4 clip = mul(candidate.projection, float4(boundCorner, 1));
        if (clip.w <= 0.00001 || clip.z < 0 || !all(isfinite(clip))) return false;
        const float3 projected = clip.xyz / clip.w;
        const float2 screen = projected.xy * float2(0.5, -0.5) + 0.5;
        minimum = min(minimum, screen);
        maximum = max(maximum, screen);
        nearest = min(nearest, projected.z);
    }
    const uint2 first = uint2(clamp(floor(minimum * viewportSize) - 1, 0, viewportSize - 1)) / tileSize;
    const uint2 last = uint2(clamp(ceil(maximum * viewportSize) + 1, 0, viewportSize - 1)) / tileSize;
    if ((last.x - first.x + 1) * (last.y - first.y + 1) > 256) return false;
    for (uint y = first.y; y <= last.y; ++y)
        for (uint x = first.x; x <= last.x; ++x)
            if (tileDepth[y * tilesWide + x] + 0.0002 >= nearest) return false;
    return true;
}

[numthreads(64, 1, 1)]
void clusterCullCS(uint3 index : SV_DispatchThreadID) {
    if (index.x >= candidateCount) return;
    const ClusterCandidate candidate = candidates[index.x];
    bool enabled = true;
    if (candidate.selectionIndex != 0xffffffff)
        enabled = selection[candidate.selectionIndex] != 0;
    const uint offset = index.x * 20;
    drawArguments.Store4(offset, uint4(enabled && !clusterOccluded(candidate) ? candidate.indexCount : 0,
                                         candidate.instanceCount, candidate.firstIndex, 0));
    drawArguments.Store(offset + 16, 0);
}

float4 hierarchyCorner(HierarchyNode node, uint index) {
    return float4((index & 1) ? node.maximum.x : node.minimum.x,
                  (index & 2) ? node.maximum.y : node.minimum.y,
                  (index & 4) ? node.maximum.z : node.minimum.z, 1);
}

float hierarchyMagnitude(float4x4 matrix, float4 source) {
    const float4 terms = mul(abs(matrix), source);
    return max(1.0, max(max(terms.x, terms.y), max(terms.z, terms.w)));
}

bool hierarchyVisible(HierarchyNode node, HierarchyParameters plan) {
    if (!plan.frustum) return true;
    bool4 outside = true;
    bool2 outsideZ = true;
    [loop]
    for (uint i = 0; i < 8; ++i) {
        const float4 boundCorner = hierarchyCorner(node, i);
        const float4 q = mul(plan.clip, mul(plan.model, boundCorner));
        if (!all(abs(q) < 1e30)) return true;
        const float tolerance = 1e-5 * hierarchyMagnitude(plan.clip, mul(abs(plan.model), abs(boundCorner)));
        outside = outside & (float4(q.w + q.x, q.w - q.x, q.w + q.y, q.w - q.y) < -tolerance);
        outsideZ = outsideZ & (float2(q.z, q.w - q.z) < -tolerance);
    }
    return !any(outside) && !any(outsideZ);
}

float hierarchyRowLength(float3 row) {
    const float3 terms = abs(row);
    const float scale = max(terms.x, max(terms.y, terms.z));
    return scale == 0 ? 0 : scale * length(terms / scale);
}

float hierarchyProjectedError(HierarchyNode node, HierarchyParameters plan) {
    const float4x4 matrix = mul(plan.clip, plan.model);
    const float dw = hierarchyRowLength(matrix[3].xyz) * node.error;
    const float dz = hierarchyRowLength(matrix[2].xyz) * node.error;
    float minW = 1e30;
    float2 maxXy = 0;
    [loop]
    for (uint i = 0; i < 8; ++i) {
        const float4 boundCorner = hierarchyCorner(node, i);
        const float4 q = mul(plan.clip, mul(plan.model, boundCorner));
        const float tolerance = 1e-6 * hierarchyMagnitude(plan.clip, mul(abs(plan.model), abs(boundCorner)));
        if (!all(abs(q) < 1e30) || !(q.w > dw + tolerance + 1e-8) || !(q.z > dz + tolerance)) return 1e30;
        minW = min(minW, q.w - tolerance);
        maxXy = max(maxXy, (abs(q.xy) + tolerance) / (q.w - tolerance));
    }
    const float2 differential = float2(hierarchyRowLength(matrix[0].xyz), hierarchyRowLength(matrix[1].xyz)) * node.error;
    const float2 pixels = (differential + maxXy * dw) * plan.viewport.zw;
    const float result = 0.5 * max(pixels.x, pixels.y) / (minW - dw) * plan.scale;
    return (result >= 0 && result < 1e30) ? result : 1e30;
}

void requestHierarchyPage(uint requestBase, uint page, float error) {
    if (page == 0) return;
    const uint priority = uint(clamp(ceil(error * 256), 1.0, 16777215.0));
    feedback[requestBase + page] = max(feedback[requestBase + page], priority);
}

[numthreads(1, 1, 1)]
void clusterHierarchyCS(uint3 index : SV_DispatchThreadID) {
    const HierarchyParameters plan = hierarchy[index.x];
    const uint nodeBase = plan.counts.z;
    const uint requestBase = plan.counts.w;
    for (uint i = 0; i < plan.counts.x; ++i) selection[nodeBase + i] = 0;
    for (uint i = 0; i < plan.counts.y; ++i) feedback[requestBase + i] = 0;
    uint stack[9];
    stack[0] = 0;
    uint count = 1;
    uint visited = 0, selected = 0, fallback = 0;
    [loop]
    while (count != 0) {
        const uint nodeIndex = stack[--count];
        const HierarchyNode node = hierarchyNodes[nodeBase + nodeIndex];
        ++visited;
        if (!hierarchyVisible(node, plan)) continue;
        if (node.left != 0xffffffff) {
            const float error = hierarchyProjectedError(node, plan);
            if (error > 1) {
                const uint leftPage = hierarchyNodes[nodeBase + node.left].page;
                const uint rightPage = hierarchyNodes[nodeBase + node.right].page;
                requestHierarchyPage(requestBase, leftPage, error);
                requestHierarchyPage(requestBase, rightPage, error);
                if (pageReady[requestBase + leftPage] != 0 && pageReady[requestBase + rightPage] != 0) {
                    stack[count++] = node.right;
                    stack[count++] = node.left;
                    continue;
                }
                ++fallback;
            }
        }
        selection[nodeBase + nodeIndex] = 1;
        ++selected;
        requestHierarchyPage(requestBase, node.page, 1);
    }
    uint requested = 0;
    for (uint i = 1; i < plan.counts.y; ++i) requested += feedback[requestBase + i] != 0 ? 1 : 0;
    feedback[plan.statsOffset] = visited;
    feedback[plan.statsOffset + 1] = selected;
    feedback[plan.statsOffset + 2] = requested;
    feedback[plan.statsOffset + 3] = fallback;
}
