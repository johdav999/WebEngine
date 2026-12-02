#pragma once

namespace engine {
class Actor;
struct WaterfallSettings;

namespace detail {
void addWaterfallImpacts(Actor& root, const WaterfallSettings& settings);
}
}
