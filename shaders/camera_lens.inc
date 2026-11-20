// Shared GLSL/HLSL pixel operations. The host shader supplies view-clamped
// HDR/depth fetches in top-left pixel coordinates and the lens uniform.
LENS3 lensSurface(LENS2 pixel,LENS3 base) {
    if(lensRect.z<=0.0)return base;
    LENS2 local=(pixel-lensRect.xy)/lensRect.zw;
    LENS2 shift=(local*2.0-1.0)*lensEffects.z;
    if(lensEffects.z>0.0)base=LENS3(lensSceneAt(pixel+shift).r,base.g,lensSceneAt(pixel-shift).b);
    float blur=0.0;
    if(lensFocus.y>0.0) {
        float z=lensDepthAt(pixel);
        float distance=lensOptions.w>.5?LENS_MIX(lensFocus.z,lensFocus.w,z):lensFocus.z*lensFocus.w/(lensFocus.w*(1.0-z)+lensFocus.z*z);
        blur=lensFocus.y*min(1.0,abs(distance-lensFocus.x)/max(distance,.001));
    }
    float radius=max(blur,lensOptions.y);
    if(radius>.05) {
        LENS3 blurred=base*2.0;
        for(int i=0;i<8;++i) {
            float angle=float(i)*.78539816;
            blurred+=lensSceneAt(pixel+radius*LENS2(cos(angle),sin(angle)));
        }
        blurred*=.1;
        base=LENS_MIX(base,blurred,min(1.0,blur))+max(blurred-base,0.0)*min(1.0,lensOptions.y*.2);
    }
    return base;
}
LENS3 lensFinish(LENS2 pixel,LENS3 color) {
    if(lensRect.z<=0.0)return color;
    LENS2 local=(pixel-lensRect.xy)/lensRect.zw;
    LENS2 radial=local*2.0-1.0;
    color*=1.0-lensEffects.x*smoothstep(.12,1.45,dot(radial,radial));
    color*=1.0-lensEffects.w*(.5+.5*cos(pixel.y*3.14159265+lensOptions.x*3.0));
    LENS2 noisePoint=floor(pixel)+floor(lensOptions.x*24.0)*LENS2(11.0,7.0);
    float noise=LENS_FRAC(sin(dot(noisePoint,LENS2(12.9898,78.233)))*43758.5453);
    color+=(noise-.5)*lensEffects.y;
    if(lensOptions.z>.5) {
        LENS4 registers[8];
        for(int i=0;i<8;++i)registers[i]=LENS4(0.0,0.0,0.0,0.0);
        registers[0]=LENS4(color,1.0);registers[1]=LENS4(local,lensOptions.x,1.0);
        for(int i=0;i<int(lensOptions.z);++i) {
            LENS4 instruction=lensInstructions[i],k=lensConstants[i];
            LENS4 a=registers[int(instruction.z)],b=registers[int(instruction.w)],v=k;
            switch(int(instruction.x)) {
                case 1:v=a+b;break;case 2:v=a-b;break;case 3:v=a*b;break;
                case 4:v=LENS_MIX(a,b,k);break;case 5:v=sin(a);break;case 6:v=LENS_FRAC(a);break;
                case 7:v=LENS4(1.0,1.0,1.0,1.0)*dot(a.rgb,b.rgb);break;
                case 8:v=LENS4(lensSceneAt(lensRect.xy+a.xy*lensRect.zw),1.0);break;
                case 9:v=clamp(a,0.0,1.0);break;
            }
            registers[int(instruction.y)]=clamp(v,-65504.0,65504.0);
        }
        color=registers[0].rgb;
    }
    return clamp(color,0.0,1.0);
}
