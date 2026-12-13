// Compile only for the optional direct D3D12 prototype. Reuse the production
// resolve including history rejection, motion lookup and the current jitter.
#include "desktop_d3d12.hlsl"
ByteAddressBuffer temporalWeights : register(t30);

float weight(uint index) {
    uint pair = temporalWeights.Load((index / 2) * 4);
    return f16tof32((index & 1) ? pair >> 16 : pair & 65535);
}

#ifdef TEMPORAL_LINALG
#include <dx/linalg.h>
#endif

float4 neuralResolvePS(float4 position : SV_Position) : SV_Target {
    uint w, h;
    postScene.GetDimensions(w, h);
    float2 uv = position.xy * postParams.xy;
    float2 texel = 1.0 / float2(w, h);
    float3 base = aaResolve(uv, texel, postParams.z, postParams.w, postGrade.xy, postGrade.z);
    if (postParams.w < .5) return float4(base, 1);
    float2 pixel = uv * float2(w, h) + postGrade.xy - .5;
    float2 corner = (floor(pixel) + .5) * texel;
    float2 phase = frac(pixel);
    float3 nw = aaSource(corner), ne = aaSource(corner + float2(texel.x, 0));
    float3 sw = aaSource(corner + float2(0, texel.y)), se = aaSource(corner + texel);
    // Estimate coverage over the footprint of an output pixel. The ordinary
    // bilinear filter covers a whole input texel and blurs narrow silhouettes.
    float2 footprint = float2(w, h) * postParams.xy;
    float2 f = saturate((phase - .5) / footprint + .5);
    float3 spatial = lerp(lerp(nw, ne, f.x), lerp(sw, se, f.x), f.y);
    float4 values = float4(aaLuma(nw), aaLuma(ne), aaLuma(sw), aaLuma(se));
    float lo = min(min(values.x, values.y), min(values.z, values.w));
    float hi = max(max(values.x, values.y), max(values.z, values.w));
    float range = hi - lo;
    float norm = rcp(max(.02, range));
    float current = lerp(lerp(values.x, values.y, phase.x), lerp(values.z, values.w, phase.x), phase.y);
    float spatialLuma = aaLuma(spatial), baseLuma = aaLuma(base);
    float features[8] = {abs(spatialLuma-baseLuma)*norm, abs(current-baseLuma)*norm,
                         abs(spatialLuma-current)*norm, range, abs(2*(spatialLuma-lo)*norm-1),
                         abs(phase.x-.5)*2, abs(phase.y-.5)*2, 1};
    float correction = 0;
#ifdef TEMPORAL_LINALG
    using namespace dx::linalg;
    using Hidden = Matrix<ComponentType::F16, 16, 8, MatrixUse::A, MatrixScope::Thread>;
    vector<float16_t, 8> input;
    [unroll] for (uint i = 0; i < 8; ++i) input[i] = float16_t(features[i]);
    Hidden weights = Hidden::Load<MatrixLayout::RowMajor>(temporalWeights, 0, 16);
    vector<float16_t, 16> activation = Multiply<float16_t>(weights, input);
    [unroll] for (uint j = 0; j < 16; ++j) correction += max(0., float(activation[j])) * weight(128 + j);
#else
    [unroll] for (uint j = 0; j < 16; ++j) {
        float activation = 0;
        [unroll] for (uint i = 0; i < 8; ++i) activation += features[i] * weight(j * 8 + i);
        correction += max(0., activation) * weight(128 + j);
    }
#endif
    // A convex RGB blend preserves hue and cannot overshoot either predictor.
    return float4(lerp(base, spatial, saturate(correction)), 1);
}
