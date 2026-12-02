#pragma once

namespace engine {
class Actor;
struct WaterfallSettings;

namespace detail {
void addWaterfallVisuals(Actor& root, const WaterfallSettings& settings);
}
}
