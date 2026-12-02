struct Settings {output:vec4f, frame:vec4f};
@group(0) @binding(0) var source:texture_2d<f32>;
@group(0) @binding(1) var history:texture_2d<f32>;
@group(0) @binding(2) var linear:sampler;
@group(0) @binding(3) var<uniform> settings:Settings;
@group(0) @binding(4) var vectors:texture_2d<f32>;
@vertex fn vertexMain(@builtin(vertex_index) i:u32)->@builtin(position) vec4f {
    let p=array<vec2f,3>(vec2f(-1,-1),vec2f(3,-1),vec2f(-1,3));return vec4f(p[i],0,1);
}
fn src(uv:vec2f)->vec3f {return textureSampleLevel(source,linear,uv,0).rgb;}
fn old(uv:vec2f)->vec3f {return textureSampleLevel(history,linear,uv,0).rgb;}
fn luma(c:vec3f)->f32 {return dot(c,vec3f(.299,.587,.114));}
@fragment fn resolveMain(@builtin(position) p:vec4f)->@location(0) vec4f {
    let uv=p.xy*settings.output.xy;
    let texel=1./vec2f(textureDimensions(source));
    let dx=vec2f(texel.x,0);let dy=vec2f(0,texel.y);
    if(settings.output.z<1.5) {
        let center=src(uv);let mid=luma(center);
        let nw=luma(src(uv-dx-dy));let ne=luma(src(uv+dx-dy));
        let sw=luma(src(uv-dx+dy));let se=luma(src(uv+dx+dy));
        let lo=min(mid,min(min(nw,ne),min(sw,se)));let hi=max(mid,max(max(nw,ne),max(sw,se)));
        if(hi-lo<max(.0312,hi*.125)){return vec4f(center,1);}
        var dir=vec2f(-(nw+ne-sw-se),nw+sw-ne-se);
        let reduce=max((nw+ne+sw+se)/32.,1./128.);
        dir=clamp(dir/(min(abs(dir.x),abs(dir.y))+reduce),vec2f(-8),vec2f(8))*texel;
        let a=.5*(src(uv-dir/6.)+src(uv+dir/6.));
        let b=a*.5+.25*(src(uv-dir*.5)+src(uv+dir*.5));let value=luma(b);
        return vec4f(select(b,a,value<lo || value>hi),1);
    }
    let sampleUv=uv+settings.frame.xy*texel;let center=src(sampleUv);
    if(settings.output.w<.5){return vec4f(center,1);}
    let left=src(sampleUv-dx);let right=src(sampleUv+dx);
    let above=src(sampleUv-dy);let below=src(sampleUv+dy);
    let lo=min(center,min(min(left,right),min(above,below)));
    let hi=max(center,max(max(left,right),max(above,below)));
    let dims=vec2i(textureDimensions(vectors));
    let pixel=clamp(vec2i(sampleUv*vec2f(dims)),vec2i(0),dims-1);
    var packed=vec4f(0);
    if(settings.frame.z>.5){packed=round(textureLoad(vectors,pixel,0)*255);}
    if(any(packed!=vec4f(0))) {
        let code=packed.xz+packed.yw*256;
        if(any(code<vec2f(2))){return vec4f(center,1);}
        let historyUv=uv+(code-vec2f(32768))/32765;
        if(any(historyUv<vec2f(0))||any(historyUv>vec2f(1))){return vec4f(center,1);}
        let prior=old(historyUv);
        let confidence=1.-smoothstep(.08,.4,abs(luma(center-prior)));
        return vec4f(mix(center,clamp(prior,lo,hi),.85*confidence),1);
    }
    var bestUv=uv;var best=1e4f;
    for(var y=-1;y<=1;y++){for(var x=-1;x<=1;x++){
        let candidate=uv+vec2f(f32(x),f32(y))*texel;
        let error=abs(luma(center-old(candidate)))+.5*abs(luma(left-old(candidate-dx)))+
            .5*abs(luma(below-old(candidate+dy)))+.025*f32(abs(x)+abs(y));
        if(error<best){best=error;bestUv=candidate;}
    }}
    let h=clamp(old(bestUv),lo,hi);let confidence=1.-smoothstep(.08,.4,best);
    return vec4f(mix(center,h,.85*confidence),1);
}
@fragment fn presentMain(@builtin(position) p:vec4f)->@location(0) vec4f {
    return textureLoad(source,vec2i(p.xy),0);
}

struct MotionDraw { viewProjection:mat4x4f, model:mat4x4f, previous:mat4x4f, scaleAndJitter:vec4f };
struct MotionBone { transform:mat4x4f, normal:mat4x4f };
@group(0) @binding(5) var<uniform> motion:MotionDraw;
@group(0) @binding(6) var<storage,read> currentBones:array<MotionBone>;
@group(0) @binding(7) var<storage,read> previousBones:array<MotionBone>;
struct MotionOutput {
    @builtin(position) position:vec4f,
    @location(0) current:vec4f,
    @location(1) previous:vec4f
};
fn motionVertex(current:vec3f,previous:vec3f)->MotionOutput {
    let clip=motion.viewProjection*(motion.model*vec4f(current,1));
    return MotionOutput(clip,clip,motion.previous*vec4f(previous,1));
}
@vertex fn motionRigid(@location(0) p:vec3f)->MotionOutput {
    return motionVertex(p,p);
}
@vertex fn motionSkinned(@location(0) p:vec3f,@location(1) joints:vec4u,
                          @location(2) weights:vec4f)->MotionOutput {
    var current=vec3f(0);var previous=vec3f(0);
    for(var i=0u;i<4u;i++) {
        current+=weights[i]*(currentBones[joints[i]].transform*vec4f(p,1)).xyz;
        previous+=weights[i]*(previousBones[joints[i]].transform*vec4f(p,1)).xyz;
    }
    return motionVertex(current,previous);
}
@fragment fn motionFragment(input:MotionOutput)->@location(0) vec4f {
    if(input.previous.w<=0){return vec4f(1./255,0,0,0);}
    let prior=input.previous.xyz/input.previous.w;
    if(any(abs(prior.xy)>vec2f(1))||prior.z<0||prior.z>1){return vec4f(1./255,0,0,0);}
    let delta=(prior.xy-input.current.xy/input.current.w)*motion.scaleAndJitter.xy+motion.scaleAndJitter.zw;
    let code=vec2u(round(clamp(delta,vec2f(-1),vec2f(1))*32765+32768));
    return vec4f(f32(code.x%256u),f32(code.x/256u),f32(code.y%256u),f32(code.y/256u))/255.;
}
