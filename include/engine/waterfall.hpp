#pragma once
#include "engine/prefab_asset.hpp"
#include <array>

namespace engine {
enum class WaterfallProfile { Curtain, ClearSpillway };

// Local metres. Origin is the centre of the lip, X spans the width, +Z is downstream.
struct WaterfallSettings {
    float width=3, dropHeight=4;
    float flowSpeed=1.5f, sprayIntensity=1;
    WaterfallProfile profile = WaterfallProfile::Curtain;
    // A clear spillway may flare from a smaller lip to width at the impact.
    // Zero uses width at the lip and the default reach for the drop height.
    float lipWidth=0, impactOffset=0;
    void validate() const;
};
float waterfallImpactOffset(const WaterfallSettings& settings);
// Optional animation for a ClearSpillway's waterfall.sheet component. Pass
// simulation seconds (plus any placement offset) to MeshComponent::setMorphWeights.
std::array<float,2> spillwayMorphWeights(const WaterfallSettings& settings, double seconds);
std::shared_ptr<const PrefabAsset> makeWaterfallPrefab(const WaterfallSettings& settings={});
}
