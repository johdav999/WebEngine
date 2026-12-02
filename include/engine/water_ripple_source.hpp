#pragma once
#include "engine/component.hpp"
#include "engine/water.hpp"

namespace engine {
// Periodic expanding rings at a local origin. No update callback or retained clock.
class WaterRippleSourceComponent final : public Component {
public:
    using Component::Component;
    std::string_view typeName() const noexcept override { return "WaterRippleSourceComponent"; }
    float interval=1, phase=0;
    WaterInteraction ripple;
    void validate() const override;
    PeriodicWaterRipple worldRipple(const Mat4& world) const;
};
}
