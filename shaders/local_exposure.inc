// HDR spatial exposure. Each tap is clamped to the originating camera's
// rectangle. Range weights limit light bleeding across bright edges.
float localExposureLogLuma(EXPOSURE3 rgb) {
    return log2(max(dot(max(rgb,0.0),EXPOSURE3(.2126,.7152,.0722)),.0001));
}
float localExposureGain(EXPOSURE2 pixel,EXPOSURE3 center,float globalEv) {
    if(localExposure.x<=0.0||localExposureRect.z<=0.0)return 1.0;
    float centerEv=localExposureLogLuma(center);
    float sum=4.0*centerEv;
    float weights=4.0;
    EXPOSURE2 lo=localExposureRect.xy+.5;
    EXPOSURE2 hi=localExposureRect.xy+localExposureRect.zw-.5;
    for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x) {
        if(x==0&&y==0)continue;
        EXPOSURE2 tap=clamp(pixel+EXPOSURE2(float(x),float(y))*localExposure.y,lo,hi);
        float ev=localExposureLogLuma(localExposureColorAt(tap));
        float weight=exp2(-localExposure.w*abs(ev-centerEv));
        sum+=ev*weight;
        weights+=weight;
    }
    float correction=clamp(log2(.18)-(sum/weights+globalEv),-localExposure.z,localExposure.z);
    return exp2(correction*localExposure.x);
}
