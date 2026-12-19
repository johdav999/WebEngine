cbuffer ScreenSpaceAo : register(b6) {
    float4x4 aoInverseProjection;
    float4 aoViewport,aoBounds,aoOptions;
};

#ifdef AO_MULTISAMPLE
Texture2DMS<float,4> aoDepth : register(t22);
float aoReadDepth(int2 pixel) {
    float closest=1;
    [unroll] for(int sampleIndex=0;sampleIndex<4;++sampleIndex)
        closest=min(closest,aoDepth.Load(pixel,sampleIndex));
    return closest;
}
#else
Texture2D<float> aoDepth : register(t20);
float aoReadDepth(int2 pixel) { return aoDepth.Load(int3(pixel,0)); }
#endif

#define vec2 float2
#define vec3 float3
#define vec4 float4
#define ivec2 int2
#define AO_Y_SIGN -1.
#define AO_UNPROJECT(point) mul(aoInverseProjection, point)
#include "screen_space_ao.inc"

#ifdef AO_MULTISAMPLE
float4 screenSpaceAoMsPS(float4 position : SV_Position) : SV_Target {
#else
float4 screenSpaceAoPS(float4 position : SV_Position) : SV_Target {
#endif
    return float4(ambientVisibility(position.xy).xxx,1);
}
