struct Lens {
    rect:vec4f,effects:vec4f,focus:vec4f,options:vec4f,
    instructions:array<vec4f,16>,constants:array<vec4f,16>
};
// 0 specializes ordinary HDR, 1 the stock optics, 2 the custom program.
override cameraLensMode:u32=0u;
@group(0) @binding(4) var<uniform> lens:Lens;
@group(0) @binding(5) var lensDepth:texture_2d<f32>;
fn lensSceneAt(pixel:vec2f)->vec3f {
    let texel=clamp(pixel,lens.rect.xy+.5,lens.rect.xy+lens.rect.zw-.5);
    return textureSampleLevel(scene,linearSampler,texel/vec2f(textureDimensions(scene)),0).rgb;
}
fn lensSurface(pixel:vec2f,original:vec3f)->vec3f {
    if(cameraLensMode==0u || lens.rect.z<=0){return original;}
    var base=original;
    let local=(pixel-lens.rect.xy)/lens.rect.zw;
    let shift=(local*2-1)*lens.effects.z;
    if(lens.effects.z>0){base=vec3f(lensSceneAt(pixel+shift).r,base.g,lensSceneAt(pixel-shift).b);}
    var blur=0.0;
    if(lens.focus.y>0) {
        let z=textureLoad(lensDepth,vec2i(pixel),0).r;
        let distance=select(lens.focus.z*lens.focus.w/(lens.focus.w*(1-z)+lens.focus.z*z),mix(lens.focus.z,lens.focus.w,z),lens.options.w>.5);
        blur=lens.focus.y*min(1.0,abs(distance-lens.focus.x)/max(distance,.001));
    }
    let radius=max(blur,lens.options.y);
    if(radius>.05) {
        var blurred=base*2;
        for(var i=0;i<8;i++){let angle=f32(i)*.78539816;blurred+=lensSceneAt(pixel+radius*vec2f(cos(angle),sin(angle)));}
        blurred*=.1;
        base=mix(base,blurred,min(1.0,blur))+max(blurred-base,vec3f(0))*min(1.0,lens.options.y*.2);
    }
    return base;
}
fn lensFinish(pixel:vec2f,original:vec3f)->vec3f {
    if(cameraLensMode==0u || lens.rect.z<=0){return original;}
    let local=(pixel-lens.rect.xy)/lens.rect.zw;
    let radial=local*2-1;
    var color=original*(1-lens.effects.x*smoothstep(.12,1.45,dot(radial,radial)));
    color*=1-lens.effects.w*(.5+.5*cos(pixel.y*3.14159265+lens.options.x*3));
    let noisePoint=floor(pixel)+floor(lens.options.x*24)*vec2f(11,7);
    let noise=fract(sin(dot(noisePoint,vec2f(12.9898,78.233)))*43758.5453);
    color+=(noise-.5)*lens.effects.y;
    if(cameraLensMode==2u && lens.options.z>.5) {
        var registers:array<vec4f,8>;
        registers[0]=vec4f(color,1);registers[1]=vec4f(local,lens.options.x,1);
        for(var i=0u;i<u32(lens.options.z);i++) {
            let instruction=vec4u(lens.instructions[i]);let k=lens.constants[i];
            let a=registers[instruction.z];let b=registers[instruction.w];var v=k;
            switch(instruction.x) {
                case 1u:{v=a+b;} case 2u:{v=a-b;} case 3u:{v=a*b;}
                case 4u:{v=mix(a,b,k);} case 5u:{v=sin(a);} case 6u:{v=fract(a);}
                case 7u:{v=vec4f(dot(a.rgb,b.rgb));}
                case 8u:{v=vec4f(lensSceneAt(lens.rect.xy+a.xy*lens.rect.zw),1);}
                case 9u:{v=clamp(a,vec4f(0),vec4f(1));} default:{}
            }
            registers[instruction.y]=clamp(v,vec4f(-65504),vec4f(65504));
        }
        color=registers[0].rgb;
    }
    return clamp(color,vec3f(0),vec3f(1));
}
