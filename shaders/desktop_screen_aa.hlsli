#define AA2 float2
#define AA3 float3
#define AA_MIX lerp
float3 aaSource(float2 uv){return postScene.SampleLevel(environmentSampler,uv,0).rgb;}
float3 aaHistory(float2 uv){return postBloom.SampleLevel(environmentSampler,uv,0).rgb;}
Texture2D postMotion : register(t29);
float2 aaMotion(float2 uv) {
    uint w,h;postMotion.GetDimensions(w,h);
    const int2 pixel=clamp(int2(uv*float2(w,h)),int2(0,0),int2(w,h)-1);
    const float4 packed=round(postMotion.Load(int3(pixel,0))*255);
    return packed.xz+packed.yw*256;
}
#include "screen_aa.inc"
float4 screenAaPS(float4 p:SV_Position):SV_Target {
    uint w,h;postScene.GetDimensions(w,h);
    return float4(aaResolve(p.xy*postParams.xy,1./float2(w,h),postParams.z,postParams.w,postGrade.xy,postGrade.z),1);
}

StructuredBuffer<Bone> previousBones : register(t28);
struct MotionOutput {float4 position:SV_Position;float4 current:TEXCOORD0;float4 previous:TEXCOORD1;};
MotionOutput motionVertex(float3 current,float3 previous) {
    MotionOutput output;
    // b0 supplies the window view. The motion pass uses b1's matrix and tint
    // prefix for current model, previous combined transform, and UV scale/jitter.
    output.current=mul(viewProjection,mul(model,float4(current,1)));
    output.position=output.current;
    output.previous=mul(normalMatrix,float4(previous,1));
    return output;
}
MotionOutput motionRigidVS(float3 position:POSITION) {return motionVertex(position,position);}
MotionOutput motionSkinVS(float3 position:POSITION,uint4 joints:BLENDINDICES,float4 weights:BLENDWEIGHT) {
    float3 current=0,previous=0;
    [unroll] for(uint i=0;i<4;++i) {
        current+=weights[i]*mul(bones[joints[i]].transform,float4(position,1)).xyz;
        previous+=weights[i]*mul(previousBones[joints[i]].transform,float4(position,1)).xyz;
    }
    return motionVertex(current,previous);
}
float4 motionPS(MotionOutput input):SV_Target {
    if(input.previous.w<=0)return float4(1./255,0,0,0);
    const float3 prior=input.previous.xyz/input.previous.w;
    if(any(abs(prior.xy)>1)||prior.z<0||prior.z>1)return float4(1./255,0,0,0);
    const float2 delta=(prior.xy-input.current.xy/input.current.w)*tint.xy+tint.zw;
    const uint2 code=uint2(round(clamp(delta,-1,1)*32765+32768));
    return float4(code.x%256,code.x/256,code.y%256,code.y/256)/255.;
}
