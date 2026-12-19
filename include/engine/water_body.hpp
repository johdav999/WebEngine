#pragma once
#include "engine/ocean.hpp"

namespace engine {
// A river, lake or ocean is a source-local convex footprint. Adjacent profiles
// overlap to blend their properties while sharing one mean surface elevation.
struct WaterBodyProfile {
    WaterRegion region;
    Vec2 flow{}; // Metres per second.
    float blendDistance=4, waveAmplitude=.12f, wavelength=3, foamStrength=.2f;
};
struct WaterBodySample {
    Vec2 flow{};
    float depth=0, height=0, foam=0;
    Vec3 normal{0,1,0};
};
struct WaterBodyDetail {
    float nearSpacing=1, farSpacing=8, nearRadius=12;
    std::uint32_t foamResolution=64;
};
// Immutable portable data and queries. The caller owns clock, scene lifetime
// and all forces applied to boats. The mesh never decides water membership.
class WaterBodyField {
public:
    static WaterBodyField create(std::span<const WaterBodyProfile>,float meanElevation=0);
    std::optional<WaterBodySample> sample(Vec2 localXZ,double seconds,const OceanFrame* spectrum=nullptr) const;
    OceanSurface buildSurface(Vec2 localFocus,double seconds,const WaterBodyDetail& detail={},
                              const OceanFrame* spectrum=nullptr) const;
    float meanElevation() const {return elevation_;}
private:
    WaterBodyField()=default;
    struct Body {WaterBodyProfile profile;Vec2 minimum,maximum;std::vector<std::array<float,4>> planes;};
    std::optional<WaterBodySample> evaluate(Vec2,double,const OceanFrame*) const;
    float elevation_=0;
    Vec2 minimum_{},maximum_{};
    std::vector<Body> bodies_;
};
}
