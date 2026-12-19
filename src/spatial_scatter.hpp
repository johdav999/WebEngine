#pragma once
#include "engine/math.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace engine::spatial_scatter {
inline std::uint64_t mix(std::uint64_t value) {
    value+=0x9e3779b97f4a7c15ull;
    value=(value^(value>>30))*0xbf58476d1ce4e5b9ull;
    value=(value^(value>>27))*0x94d049bb133111ebull;
    return value^(value>>31);
}
inline std::uint64_t identity(std::uint64_t seed,std::uint32_t rule,std::int32_t x,std::int32_t z) {
    return mix(mix(mix(seed^rule)^std::uint32_t(x))^std::uint32_t(z));
}
inline float unit(std::uint64_t value) {return float(mix(value)>>40)*(1.0f/16777216.0f);}
inline double step(float minimumSpacing,float density) {
    return std::max(double(minimumSpacing)/.6,std::sqrt(1.0/double(density)));
}
inline Vec2 jitter(std::int32_t x,std::int32_t z,double step,std::uint64_t hash) {
    return {float((x+.3+.4*unit(hash))*step),float((z+.3+.4*unit(hash+1))*step)};
}
}
