// Shared by the HLSL and GLSL entry points. The depth reader and clip convention
// are supplied by each backend.
vec4 aoSurfaceAt(vec2 pixel) {
    if(pixel.x<aoBounds.x || pixel.y<aoBounds.y ||
       pixel.x>=aoBounds.z || pixel.y>=aoBounds.w) return vec4(0,0,0,0);
    float depth=aoReadDepth(ivec2(pixel));
    if(depth>=1.) return vec4(0,0,0,0);
    vec2 ndc=((floor(pixel)+.5-aoViewport.xy)/aoViewport.zw)*2.-1.;
    ndc.y*=AO_Y_SIGN;
    vec4 reconstructed=AO_UNPROJECT(vec4(ndc,depth,1.));
    return vec4(reconstructed.xyz/reconstructed.w,1.);
}

vec3 aoTangent(vec4 negative, vec4 positive, vec3 center) {
    vec3 n=center-negative.xyz;
    vec3 p=positive.xyz-center;
    if(negative.w==0.) return positive.w*p;
    if(positive.w==0.) return n;
    return dot(n,n)<dot(p,p) ? n : p;
}

float ambientVisibility(vec2 pixel) {
    vec4 surface=aoSurfaceAt(pixel);
    if(surface.w==0.) return 1.;
    vec3 center=surface.xyz;
    vec3 tangentX=aoTangent(aoSurfaceAt(pixel-vec2(1,0)),aoSurfaceAt(pixel+vec2(1,0)),center);
    vec3 tangentY=aoTangent(aoSurfaceAt(pixel-vec2(0,1)),aoSurfaceAt(pixel+vec2(0,1)),center);
    vec3 normal=cross(tangentX,tangentY);
    float normalLength=length(normal);
    if(normalLength<1.e-12) return 1.;
    normal/=normalLength;
    vec3 toCamera=aoOptions.w>.5 ? -center : vec3(0,0,1);
    if(dot(normal,toCamera)<0.) normal=-normal;
    float radius=aoOptions.x;
    float radiusPixels=radius*aoOptions.z;
    if(aoOptions.w>.5) radiusPixels/=max(abs(center.z),.001);
    radiusPixels=min(radiusPixels,128.);
    if(radiusPixels<2.) return 1.;

    float occlusion=0.;
    vec2 axis=vec2(radiusPixels,0.);
    for(int direction=0;direction<12;++direction) {
        float horizon=0.;
        float profile=0.;
        for(int step=1;step<=3;++step) {
            // Stagger the radii of adjacent directions to break up concentric bands.
            float offset=.24*float(step)-.06+.08*float(direction%2);
            vec4 neighbor=aoSurfaceAt(pixel+axis*offset);
            vec3 delta=neighbor.xyz-center;
            float distance=length(delta);
            if(neighbor.w==0. || distance<=.00001 || distance>=radius) continue;
            float above=max(dot(normal,delta)/distance-.08,0.);
            float weight=1.-distance/radius;
            float contribution=above*weight*weight;
            horizon=max(horizon,contribution);
            profile+=contribution;
        }
        occlusion+=.72*horizon+.28*profile/3.;
        axis=vec2(.866025404*axis.x-.5*axis.y,.5*axis.x+.866025404*axis.y);
    }
    return 1.-min(occlusion*aoOptions.y*.3,.75);
}
