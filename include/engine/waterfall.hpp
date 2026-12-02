#pragma once
#include "engine/prefab_asset.hpp"

namespace engine {
// Local metres. Origin is the centre of the lip, X spans the width, +Z is downstream.
struct WaterfallSettings {
    float width=3, dropHeight=4;
    float flowSpeed=1.5f, sprayIntensity=1;
    void validate() const;
};
float waterfallImpactOffset(const WaterfallSettings& settings);
std::shared_ptr<const PrefabAsset> makeWaterfallPrefab(const WaterfallSettings& settings={});
}
