#version 300 es
precision highp float;
precision highp int;
uniform highp sampler2D aoDepth;
uniform mat4 aoInverseProjection;
uniform vec4 aoViewport,aoBounds,aoOptions;
out vec4 color;
#define AO_Y_SIGN 1.
#define AO_UNPROJECT(point) (aoInverseProjection*(point))
float aoReadDepth(ivec2 pixel) { return texelFetch(aoDepth,pixel,0).r; }
// SCREEN_SPACE_AO_EQUATIONS
void main() { color=vec4(vec3(ambientVisibility(gl_FragCoord.xy)),1.); }
