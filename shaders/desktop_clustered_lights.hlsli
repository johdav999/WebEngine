// Keep grid dimensions and the two-word mask in sync with desktop/light_clusters.hpp.
StructuredBuffer<uint2> clusteredLightMasks : register(t31);
StructuredBuffer<Light> clusteredLocalLights : register(t32);

uint2 directLightMask(float2 pixel,float3 world) {
    if(clusteredDepthOptions.x==0) return uint2((1u<<uint(ambientCount.w))-1u,0);
    const uint2 tile=uint2(min(saturate((pixel-clusteredViewport.xy)/clusteredViewport.zw)*float2(12,8),float2(11,7)));
    const float nearPlane=clusteredDepthOptions.y;
    const float depth=max(dot(float4(world,1),clusteredViewDepth),nearPlane);
    const float depthOffset=clusteredDepthOptions.w>0?log2(depth)-log2(nearPlane):depth-nearPlane;
    const uint slice=uint(clamp(depthOffset*clusteredDepthOptions.z,0,15));
    return clusteredLightMasks[(slice*8+tile.y)*12+tile.x];
}

uint nextDirectLight(inout uint2 mask) {
    if(mask.x!=0) {
        const uint index=firstbitlow(mask.x);
        mask.x&=mask.x-1u;
        return index;
    }
    if(mask.y!=0) {
        const uint index=firstbitlow(mask.y);
        mask.y&=mask.y-1u;
        return 32u+index;
    }
    return 64u;
}

Light directLight(uint index) {
    if(index<8u) return lights[index];
    return clusteredLocalLights[index-8u];
}
