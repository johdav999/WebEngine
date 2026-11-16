#pragma once
#include "engine/mesh.hpp"
#include "engine/water.hpp"
#include <memory>
#include <optional>

namespace engine {
// Portable spectral presentation. All distances and input positions use the
// ocean's local XZ plane; applications transform world contacts before update.
struct OceanSettings {
    std::uint32_t resolution=64,cascadeCount=3,seed=17;
    std::array<float,3> periods{128,32,8}; // Strictly decreasing, metres.
    Vec2 windDirection{1,.3f},current{};
    float windSpeed=12,amplitude=.65f,choppiness=1;
    float foamThreshold=.15f,foamGain=2,foamDecay=.6f;
    float loopPeriod=120,wakeExtent=128,wakeSpeed=4,wakeDamping=.8f;
    void validate() const;
};
struct OceanSample { Vec3 displacement{},normal{0,1,0};float foam=0; };
struct OceanSurfaceSample {Vec3 position{},normal{0,1,0};Vec2 parameter{};float foam=0;};
struct OceanDiagnostics {
    std::array<Vec2,3> wavelengthBands{}; // (exclusive minimum, inclusive maximum).
    double maxImaginaryResidual=0;
    std::uint32_t wakeSteps=0,fieldSamples=0;
};
class OceanFrame {
public:
    OceanSample sample(Vec2 localXZ) const;
    // Inverts horizontal displacement at a physical ocean-local XZ location.
    // Bounded Newton solve; nullopt on nonconvergence/folds, never a guessed height.
    std::optional<OceanSurfaceSample> surfaceAt(Vec2 localXZ) const;
    double time() const;
    std::uint64_t revision() const;
    const OceanSettings& settings() const;
    const OceanDiagnostics& diagnostics() const;
private:
    struct Data;
    std::shared_ptr<const Data> data_;
    explicit OceanFrame(std::shared_ptr<const Data>);
    friend class OceanSimulation;
};
// Owner-thread runtime with no scene, renderer, subscriptions or internal clock.
// Published frames own their values and remain usable after runtime destruction.
class OceanSimulation {
public:
    explicit OceanSimulation(const OceanSettings& settings={});
    ~OceanSimulation();
    OceanSimulation(OceanSimulation&&) noexcept;
    OceanSimulation& operator=(OceanSimulation&&) noexcept;
    OceanSimulation(const OceanSimulation&)=delete;
    OceanSimulation& operator=(const OceanSimulation&)=delete;
    void configure(const OceanSettings&); // Atomic; success clears frame/history.
    const OceanSettings& settings() const;
    std::shared_ptr<const OceanFrame> frame() const;
    // Invalid input preserves prior frame/history. Identical time+inputs returns
    // the previous frame. Rewind clears foam; large gaps do not run catch-up loops.
    std::shared_ptr<const OceanFrame> update(double seconds,
        std::span<const WaterInteraction> localSources={},std::uint32_t mask=0xffffffffu);
private:
    struct State;
    std::unique_ptr<State> state_;
};
struct OceanSurface {
    std::shared_ptr<const Mesh> mesh;
    // Linear crest foam coverage in red. Green is zero for optional shoreline coverage.
    // Use as baseColorTexture with spectralSurface.
    std::shared_ptr<const Texture> foam;
};
// Immutable render resources; subdivision changes never alter the simulation.
// The finite grid samples the same frame in local coordinates around origin.
OceanSurface makeOceanSurface(const OceanFrame&,float size=128,
    std::uint32_t divisions=128,Vec2 origin={});
} // namespace engine
