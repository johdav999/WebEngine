struct Settings { params:vec4f, grade:vec4f, local:vec4f, localRect:vec4f };
@group(0) @binding(0) var scene: texture_2d<f32>;
@group(0) @binding(1) var bloom: texture_2d<f32>;
@group(0) @binding(2) var linearSampler: sampler;
@group(0) @binding(3) var<uniform> settings: Settings;
// CAMERA_LENS
@vertex fn vertexMain(@builtin(vertex_index) i:u32) -> @builtin(position) vec4f {
    let p=array<vec2f,3>(vec2f(-1,-1),vec2f(3,-1),vec2f(-1,3));return vec4f(p[i],0,1);
}
// Reject NaN and infinity before HDR filtering can spread them to other pixels.
fn finiteHdrColor(color:vec3f) -> vec3f {
    let exponent = bitcast<vec3u>(color) & vec3u(0x7f800000u);
    return select(vec3f(0), color, exponent != vec3u(0x7f800000u));
}
fn localLogLuma(color:vec3f) -> f32 {
    return log2(max(dot(max(color,vec3f(0)),vec3f(.2126,.7152,.0722)),.0001));
}
fn localExposureGain(pixel:vec2f,center:vec3f,globalEv:f32) -> f32 {
    if(settings.local.x<=0 || settings.localRect.z<=0) {return 1;}
    let centerEv=localLogLuma(center);
    var sum=4*centerEv;
    var weights=4.0;
    let lo=settings.localRect.xy+.5;
    let hi=settings.localRect.xy+settings.localRect.zw-.5;
    for(var y=-1;y<=1;y++){for(var x=-1;x<=1;x++){
        if(x==0 && y==0) {continue;}
        let tap=clamp(pixel+vec2f(f32(x),f32(y))*settings.local.y,lo,hi);
        let ev=localLogLuma(finiteHdrColor(textureLoad(scene,vec2i(tap),0).rgb));
        let weight=exp2(-settings.local.w*abs(ev-centerEv));
        sum+=ev*weight;
        weights+=weight;
    }}
    let correction=clamp(log2(.18)-(sum/weights+globalEv),-settings.local.z,settings.local.z);
    return exp2(correction*settings.local.x);
}
// Store adapted EV in alpha. One fragment meters the composed HDR scene per frame.
@fragment fn meterMain() -> @location(0) vec4f {
    let size=vec2i(textureDimensions(scene));
    var sum=0.0;
    for(var y=0;y<16;y++){for(var x=0;x<16;x++){
        let coord=min((vec2i(x,y)*2+1)*size/32,size-1);
        let light=finiteHdrColor(textureLoad(scene,coord,0).rgb);
        sum+=log2(max(dot(light,vec3f(.2126,.7152,.0722)),.0001));
    }}
    let targetEv=clamp(log2(.18)-sum/256,-8,8);
    let previous=textureLoad(bloom,vec2i(0),0).a;
    return vec4f(0,0,0,mix(previous,targetEv,settings.grade.w));
}
@fragment fn extractMain(@builtin(position) p:vec4f) -> @location(0) vec4f {
    let size=vec2i(textureDimensions(scene));var sum=vec3f(0);
    for(var y=0;y<4;y++) {for(var x=0;x<4;x++) {
        let c=finiteHdrColor(textureLoad(scene,clamp(vec2i(p.xy)*4+vec2i(x,y),vec2i(0),size-vec2i(1)),0).rgb);
        let peak=max(max(c.x,c.y),c.z);sum+=c*(max(peak-settings.params.z,0)/max(peak,1e-5));
    }}
    var ev=0.0;if(settings.params.w>0){ev=textureLoad(bloom,vec2i(0),0).a;}
    return vec4f(sum/16,ev);
}
// Khronos PBR Neutral. Nonnegative linear Rec.709 in, bounded linear Rec.709 out.
fn pbrNeutral(color:vec3f) -> vec3f {
    let low=min(color.r,min(color.g,color.b));
    let toe=select(.04,low*(1-6.25*low),low<.08);
    let adjusted=color-vec3f(toe);
    let peak=max(adjusted.r,max(adjusted.g,adjusted.b));
    let shoulder=.76;
    if(peak<shoulder) { return adjusted; }
    let headroom=1-shoulder;
    let compressed=1-headroom*headroom/(peak+headroom-shoulder);
    let desaturate=1-1/(1+.15*(peak-compressed));
    return mix(adjusted*(compressed/peak),vec3f(compressed),desaturate);
}
@fragment fn compositeMain(@builtin(position) p:vec4f) -> @location(0) vec4f {
    let size=vec2f(textureDimensions(scene));let uv=p.xy/size;var glow=vec3f(0);var weight=0.0;
    if(settings.params.y>0) {
        for(var y=-2;y<=2;y++){for(var x=-2;x<=2;x++) {
            let w=f32((3-abs(x))*(3-abs(y)));weight+=w;
            glow+=textureSampleLevel(bloom,linearSampler,uv+vec2f(f32(x),f32(y))*2/vec2f(textureDimensions(bloom)),0).rgb*w;
        }}glow/=weight;
    }
    let center=finiteHdrColor(textureLoad(scene,vec2i(p.xy),0).rgb);
    var globalEv=0.0;
    if(settings.params.w>0){globalEv=textureLoad(bloom,vec2i(0),0).a;}
    var c=max(finiteHdrColor(lensSurface(p.xy,center))*localExposureGain(p.xy,center,globalEv)+glow*settings.params.y,vec3f(0))*settings.params.x*exp2(globalEv);
    if(settings.grade.z==1) { c=pbrNeutral(c); } else { c=c/(vec3f(1)+c); }
    c=mix(vec3f(dot(c,vec3f(.2126,.7152,.0722))),c,settings.grade.x);
    c=clamp((c-vec3f(.18))*settings.grade.y+vec3f(.18),vec3f(0),vec3f(1));
    c=lensFinish(p.xy,c);
    return vec4f(select(12.92*c,1.055*pow(c,vec3f(1.0/2.4))-.055,c>vec3f(.0031308)),1);
}
