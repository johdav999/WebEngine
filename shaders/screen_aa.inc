// Shared GLSL/HLSL equations. Sample functions clamp and filter in normalized UVs.
float aaLuma(AA3 c) {return dot(c,AA3(.299,.587,.114));}
AA3 aaResolve(AA2 uv,AA2 texel,float mode,float reuse,AA2 jitter,float useMotion) {
    AA2 dx=AA2(texel.x,0),dy=AA2(0,texel.y);
    AA3 center=aaSource(uv);
    if(mode<1.5) {
        float nw=aaLuma(aaSource(uv-dx-dy)),ne=aaLuma(aaSource(uv+dx-dy));
        float sw=aaLuma(aaSource(uv-dx+dy)),se=aaLuma(aaSource(uv+dx+dy));
        float mid=aaLuma(center),lo=min(mid,min(min(nw,ne),min(sw,se)));
        float hi=max(mid,max(max(nw,ne),max(sw,se)));
        if(hi-lo<max(.0312,hi*.125))return center;
        AA2 dir=AA2(-(nw+ne-sw-se),nw+sw-ne-se);
        float reduce=max((nw+ne+sw+se)/32.,1./128.);
        dir=clamp(dir/(min(abs(dir.x),abs(dir.y))+reduce),AA2(-8.,-8.),AA2(8.,8.))*texel;
        AA3 a=.5*(aaSource(uv-dir/6.)+aaSource(uv+dir/6.));
        AA3 b=a*.5+.25*(aaSource(uv-dir*.5)+aaSource(uv+dir*.5));
        float value=aaLuma(b);
        return value<lo || value>hi?a:b;
    }
    // Reconstruct at the output pixel's unjittered location. At reduced
    // resolution each phase contributes a different scene sample lattice.
    AA2 sampleUv=uv+jitter*texel;
    center=aaSource(sampleUv);
    if(reuse<.5)return center;
    AA3 left=aaSource(sampleUv-dx),right=aaSource(sampleUv+dx);
    AA3 above=aaSource(sampleUv-dy),below=aaSource(sampleUv+dy);
    AA3 lo=min(center,min(min(left,right),min(above,below)));
    AA3 hi=max(center,max(max(left,right),max(above,below)));
    if(useMotion>.5) {
        AA2 code=aaMotion(sampleUv);
        if(code.x!=0. || code.y!=0.) {
            if(code.x<2. || code.y<2.)return center;
            AA2 historyUv=uv+(code-32768.)/32765.;
            if(historyUv.x<0.||historyUv.y<0.||historyUv.x>1.||historyUv.y>1.)return center;
            AA3 prior=aaHistory(historyUv);
            float confidence=1.-smoothstep(.08,.4,abs(aaLuma(center-prior)));
            return AA_MIX(center,clamp(prior,lo,hi),.85*confidence);
        }
    }
    AA2 bestUv=uv;float best=1e4;
    // Local color-flow search includes a motion penalty to keep flat or repeating
    // areas stable. The surrounding samples disambiguate moving silhouettes.
    for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x) {
        AA2 candidate=uv+AA2(float(x),float(y))*texel;
        float error=abs(aaLuma(center-aaHistory(candidate)))+
            .5*abs(aaLuma(left-aaHistory(candidate-dx)))+
            .5*abs(aaLuma(below-aaHistory(candidate+dy)))+.025*float(abs(x)+abs(y));
        if(error<best){best=error;bestUv=candidate;}
    }
    AA3 history=clamp(aaHistory(bestUv),lo,hi);
    float confidence=1.-smoothstep(.08,.4,best);
    return AA_MIX(center,history,.85*confidence);
}
