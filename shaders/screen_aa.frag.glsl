#version 300 es
precision highp float;
precision highp int;
uniform sampler2D sourceImage,historyImage,motionImage;
uniform vec4 aaOutput,aaFrame;
out vec4 color;
#define AA2 vec2
#define AA3 vec3
#define AA_MIX mix
vec3 aaSource(vec2 uv){return texture(sourceImage,uv).rgb;}
vec3 aaHistory(vec2 uv){return texture(historyImage,uv).rgb;}
vec2 aaMotion(vec2 uv){
    ivec2 size=textureSize(motionImage,0);
    ivec2 pixel=clamp(ivec2(uv*vec2(size)),ivec2(0),size-1);
    vec4 encoded=round(texelFetch(motionImage,pixel,0)*255.);
    return encoded.xz+encoded.yw*256.;
}
// SCREEN_AA_EQUATIONS
void main(){
    color=vec4(aaResolve(gl_FragCoord.xy*aaOutput.xy,1./vec2(textureSize(sourceImage,0)),
                         aaOutput.z,aaOutput.w,aaFrame.xy,aaFrame.z),1);
}
