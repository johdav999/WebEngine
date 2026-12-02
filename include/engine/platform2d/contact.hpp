#pragma once

#include "engine/math.hpp"
#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>

namespace engine::platform2d {

struct Bounds {
    Vec2 minimum;
    Vec2 maximum;
};

// Return the first normalized time in [0, 1] when the segment reaches the
// inclusive bounds. For moving targets, subtract their previous and current
// origins from the corresponding endpoints and supply target-local bounds.
inline std::optional<float> firstContact(Vec2 previous, Vec2 current, Bounds bounds) {
    const auto finite = [](Vec2 point) {
        return std::isfinite(point.x) && std::isfinite(point.y);
    };
    if (!finite(previous) || !finite(current) || !finite(bounds.minimum) ||
        !finite(bounds.maximum) || bounds.minimum.x > bounds.maximum.x ||
        bounds.minimum.y > bounds.maximum.y)
        throw std::invalid_argument("Invalid Platform2D contact segment or bounds");

    double enter = 0;
    double leave = 1;
    const auto clip = [&](double from, double to, double low, double high) {
        const double delta = to - from;
        if (delta == 0) return from >= low && from <= high;
        const double first = (low - from) / delta;
        const double last = (high - from) / delta;
        enter = std::max(enter, std::min(first, last));
        leave = std::min(leave, std::max(first, last));
        return enter <= leave;
    };
    if (clip(previous.x, current.x, bounds.minimum.x, bounds.maximum.x) &&
        clip(previous.y, current.y, bounds.minimum.y, bounds.maximum.y))
        return static_cast<float>(enter);
    return std::nullopt;
}

} // namespace engine::platform2d
