#pragma once
#include "engine/facial_animation.hpp"
#include "engine/mesh.hpp"
#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace engine {
struct MetaHumanDnaOptions {
    std::uint16_t lod=0;
    std::size_t maxFileBytes=256u*1024u*1024u;
    // Limit for each Epic reader/rig allocator (asset and individual instances).
    std::size_t maxMemoryBytes=768u*1024u*1024u;
    // Maximum estimated live evaluation scratch plus one newly produced frame.
    // Caller-retained prior immutable frames are owned/budgeted by the caller.
    std::size_t maxWorkingBytes=128u*1024u*1024u;
    std::size_t maxVertices=500000,maxTriangles=1000000;
};
struct MetaHumanDnaMesh {
    std::string name;
    std::shared_ptr<const Mesh> mesh;
};
// Immutable imported DNA. No file IO, renderer, actor, audio or application clock.
// DNA versions 2.1..2.8. Unknown custom layers are ignored by the Epic reader.
// Geometry is right-handed Y-up metres with top-left texture coordinates.
class MetaHumanDnaAsset final {
public:
    static std::shared_ptr<const MetaHumanDnaAsset> load(std::span<const std::byte>,const MetaHumanDnaOptions& ={});
    ~MetaHumanDnaAsset();
    const std::vector<MetaHumanDnaMesh>& meshes() const;
    const std::vector<std::string>& rawControlNames() const;
    const std::vector<std::string>& animatedMapNames() const;
    const std::string& name() const;
    std::size_t jointCount() const;
    std::uint16_t lod() const;
    std::uint16_t formatGeneration() const;
    std::uint16_t formatVersion() const;
private:
    struct Impl;
    explicit MetaHumanDnaAsset(std::unique_ptr<Impl>);
    std::unique_ptr<Impl> impl_;
    friend class MetaHumanDnaInstance;
};
struct MetaHumanDnaFrame {
    std::vector<std::shared_ptr<const MorphPose>> meshes;
    std::vector<float> animatedMaps;
    std::uint64_t revision=0;
};
// Caller-owned and owner-thread only. One instance per animated character.
// Complete finite control input is validated before evaluation/publication.
// Missing controls are neutral; unknown/duplicate controls reject.
class MetaHumanDnaInstance final {
public:
    explicit MetaHumanDnaInstance(std::shared_ptr<const MetaHumanDnaAsset>);
    ~MetaHumanDnaInstance();
    MetaHumanDnaInstance(const MetaHumanDnaInstance&)=delete;
    MetaHumanDnaInstance& operator=(const MetaHumanDnaInstance&)=delete;
    const MetaHumanDnaFrame& evaluate(std::span<const FacialChannelValue> rawControls);
    const MetaHumanDnaFrame& frame() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace engine
