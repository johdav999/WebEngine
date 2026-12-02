#include "engine/waterfall.hpp"
#include "waterfall_impacts.hpp"
#include "waterfall_visuals.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace engine {
void WaterfallSettings::validate() const {
    auto between=[](float value,float low,float high) {
        return std::isfinite(value) && value>=low && value<=high;
    };
    if(!between(width,.25f,64) || !between(dropHeight,.25f,64) ||
       !between(flowSpeed,0,10) || !between(sprayIntensity,0,2))
        throw std::invalid_argument("Invalid waterfall width, drop height, flow speed or spray intensity");
}

float waterfallImpactOffset(const WaterfallSettings& settings) {
    return std::min(settings.dropHeight*.32f,1.2f);
}

std::shared_ptr<const PrefabAsset> makeWaterfallPrefab(const WaterfallSettings& settings) {
    settings.validate();
    auto root=std::make_unique<Actor>("Waterfall");
    detail::addWaterfallVisuals(*root,settings);
    detail::addWaterfallImpacts(*root,settings);
    return PrefabAsset::create(std::move(root),"Waterfall");
}
}
