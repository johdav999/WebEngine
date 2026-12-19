#version 300 es
precision highp float;
precision highp int;
uniform highp sampler2D sourceColor,bloomColor;
uniform vec4 params,grade;
uniform vec4 localExposure,localExposureRect;
uniform highp sampler2D lensDepth;
uniform vec4 lensRect,lensEffects,lensFocus,lensOptions,lensInstructions[16],lensConstants[16];
vec3 lensSceneAt(vec2 pixel) {
    vec2 size=vec2(textureSize(sourceColor,0));
    vec2 texel=clamp(pixel,lensRect.xy+.5,lensRect.xy+lensRect.zw-.5);
    return textureLod(sourceColor,vec2(texel.x,size.y-texel.y)/size,0.0).rgb;
}
float lensDepthAt(vec2 pixel) {
    return texelFetch(lensDepth,ivec2(pixel.x,float(textureSize(lensDepth,0).y)-pixel.y),0).r;
}
#define LENS2 vec2
#define LENS3 vec3
#define LENS4 vec4
#define LENS_MIX mix
#define LENS_FRAC fract
// CAMERA_LENS
uniform bool extractBloom,meterExposure;
out vec4 outputColor;
// Khronos PBR Neutral. Nonnegative linear Rec.709 in, bounded linear Rec.709 out.
vec3 pbrNeutral(vec3 color) {
    float low=min(color.r,min(color.g,color.b));
    float toe=low<.08 ? low*(1.0-6.25*low) : .04;
    vec3 adjusted=color-vec3(toe);
    float peak=max(adjusted.r,max(adjusted.g,adjusted.b));
    const float shoulder=.76;
    if(peak<shoulder) return adjusted;
    const float headroom=1.0-shoulder;
    float compressed=1.0-headroom*headroom/(peak+headroom-shoulder);
    float desaturate=1.0-1.0/(1.0+.15*(peak-compressed));
    return mix(adjusted*(compressed/peak),vec3(compressed),desaturate);
}
// Reject NaN and infinity before HDR filtering can spread them to other pixels.
vec3 finiteHdrColor(vec3 color) {
    uvec3 exponent = floatBitsToUint(color) & uvec3(0x7f800000u);
    return mix(vec3(0), color, notEqual(exponent, uvec3(0x7f800000u)));
}
vec3 localExposureColorAt(vec2 pixel) {
    return finiteHdrColor(texelFetch(sourceColor,
        ivec2(pixel.x,float(textureSize(sourceColor,0).y)-pixel.y),0).rgb);
}
#define EXPOSURE2 vec2
#define EXPOSURE3 vec3
// LOCAL_EXPOSURE
void main() {
    ivec2 size=textureSize(sourceColor,0);
    if(meterExposure) {
        float sum=0.0;
        for(int y=0;y<16;y++)for(int x=0;x<16;x++){
            ivec2 pixel=min((ivec2(x,y)*2+1)*size/32,size-1);
            sum+=log2(max(dot(finiteHdrColor(texelFetch(sourceColor,pixel,0).rgb),vec3(.2126,.7152,.0722)),.0001));
        }
        float target=clamp(log2(.18)-sum/256.0,-8.0,8.0);
        outputColor=vec4(0,0,0,mix(texelFetch(bloomColor,ivec2(0),0).a,target,grade.w));return;
    }
    if(extractBloom) {
        vec3 sum=vec3(0);
        for(int y=0;y<4;y++)for(int x=0;x<4;x++) {
            vec3 c=finiteHdrColor(texelFetch(sourceColor,clamp(ivec2(gl_FragCoord.xy)*4+ivec2(x,y),ivec2(0),size-1),0).rgb);
            float peak=max(max(c.x,c.y),c.z);sum+=c*(max(peak-params.z,0.0)/max(peak,1e-5));
        }
        outputColor=vec4(sum/16.0,params.w>0.0?texelFetch(bloomColor,ivec2(0),0).a:0.0);return;
    }
    vec2 uv=gl_FragCoord.xy/vec2(size);vec3 glow=vec3(0);float weight=0.0;
    if(params.y>0.0) {
        for(int y=-2;y<=2;y++)for(int x=-2;x<=2;x++) {
            float w=float((3-abs(x))*(3-abs(y)));weight+=w;
            glow+=texture(bloomColor,uv+vec2(x,y)*2.0/vec2(textureSize(bloomColor,0))).rgb*w;
        }glow/=weight;
    }
    vec2 lensPixel=vec2(gl_FragCoord.x,float(size.y)-gl_FragCoord.y);
    vec3 center=localExposureColorAt(lensPixel);
    float globalEv=params.w>0.0?texelFetch(bloomColor,ivec2(0),0).a:0.0;
    vec3 c=max(finiteHdrColor(lensSurface(lensPixel,center))*localExposureGain(lensPixel,center,globalEv)+glow*params.y,vec3(0))*params.x*exp2(globalEv);
    c=grade.z==1.0 ? pbrNeutral(c) : c/(vec3(1)+c);
    c=mix(vec3(dot(c,vec3(.2126,.7152,.0722))),c,grade.x);
    c=clamp((c-vec3(.18))*grade.y+vec3(.18),vec3(0),vec3(1));
    c=lensFinish(lensPixel,c);
    outputColor=vec4(mix(12.92*c,1.055*pow(c,vec3(1.0/2.4))-.055,greaterThan(c,vec3(.0031308))),1);
}
