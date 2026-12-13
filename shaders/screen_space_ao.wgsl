struct AmbientOcclusion {
    inverseProjection: mat4x4f,
    viewport: vec4f,
    bounds: vec4f,
    options: vec4f,
}
@group(0) @binding(0) var aoDepth: texture_depth_2d;
@group(0) @binding(1) var<uniform> ao: AmbientOcclusion;

@vertex fn vertexMain(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
    let positions=array(vec2f(-1,-1),vec2f(3,-1),vec2f(-1,3));
    return vec4f(positions[i],0,1);
}

fn readDepth(pixel: vec2i) -> f32 {
    // The multisampled variant replaces this bound and the depth binding type.
    const samples=1;
    var closest=1.;
    for(var i=0;i<samples;i++) { closest=min(closest,textureLoad(aoDepth,pixel,i)); }
    return closest;
}

fn surfaceAt(pixel: vec2f) -> vec4f {
    if(any(pixel<ao.bounds.xy) || any(pixel>=ao.bounds.zw)) { return vec4f(0); }
    let depth=readDepth(vec2i(pixel));
    if(depth>=1.) { return vec4f(0); }
    let ndc=((floor(pixel)+.5-ao.viewport.xy)/ao.viewport.zw)*2.-1.;
    let reconstructed=ao.inverseProjection*vec4f(ndc.x,-ndc.y,depth,1);
    return vec4f(reconstructed.xyz/reconstructed.w,1);
}

fn tangent(negative: vec4f, positive: vec4f, center: vec3f) -> vec3f {
    let n=center-negative.xyz;
    let p=positive.xyz-center;
    if(negative.w==0.) { return positive.w*p; }
    if(positive.w==0.) { return n; }
    return select(p,n,dot(n,n)<dot(p,p));
}

fn ambientVisibility(pixel: vec2f) -> f32 {
    let surface=surfaceAt(pixel);
    if(surface.w==0.) { return 1.; }
    let center=surface.xyz;
    let tangentX=tangent(surfaceAt(pixel-vec2f(1,0)),surfaceAt(pixel+vec2f(1,0)),center);
    let tangentY=tangent(surfaceAt(pixel-vec2f(0,1)),surfaceAt(pixel+vec2f(0,1)),center);
    var normal=cross(tangentX,tangentY);
    let normalLength=length(normal);
    if(normalLength<1e-12) { return 1.; }
    normal/=normalLength;
    let toCamera=select(vec3f(0,0,1),-center,ao.options.w>.5);
    if(dot(normal,toCamera)<0.) { normal=-normal; }
    let radius=ao.options.x;
    var radiusPixels=radius*ao.options.z;
    if(ao.options.w>.5) { radiusPixels/=max(abs(center.z),.001); }
    radiusPixels=min(radiusPixels,128.);
    if(radiusPixels<2.) { return 1.; }

    var occlusion=0.;
    var axis=vec2f(radiusPixels,0);
    for(var direction=0;direction<12;direction++) {
        var horizon=0.;
        var profile=0.;
        for(var step=1;step<=3;step++) {
            // Stagger the radii of adjacent directions to break up concentric bands.
            let offset=.24*f32(step)-.06+.08*f32(direction%2);
            let neighbor=surfaceAt(pixel+axis*offset);
            let delta=neighbor.xyz-center;
            let distance=length(delta);
            if(neighbor.w==0. || distance<=.00001 || distance>=radius) { continue; }
            let above=max(dot(normal,delta)/distance-.08,0.);
            let weight=1.-distance/radius;
            let contribution=above*weight*weight;
            horizon=max(horizon,contribution);
            profile+=contribution;
        }
        occlusion+=.72*horizon+.28*profile/3.;
        axis=vec2f(.866025404*axis.x-.5*axis.y,.5*axis.x+.866025404*axis.y);
    }
    return 1.-min(occlusion*ao.options.y*.3,.75);
}

@fragment fn fragmentMain(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let visibility=ambientVisibility(position.xy);
    return vec4f(vec3f(visibility),1);
}
