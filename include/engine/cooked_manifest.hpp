#pragma once
#include "engine/assets.hpp"
#include <map>

namespace engine {
enum class CookedKind { Mesh, Texture, Terrain };

struct CookedAssetEntry {
    AssetId id;
    CookedKind kind;
    std::string sha256;
    std::size_t bytes;
    std::vector<AssetId> dependencies;
    // Checks the digest, kind and size before deriving a confined object path.
    std::string objectPath() const;
};

// Immutable release catalogue. Loader factories run on the owner at mount.
// Runtime loaders own their copied locations and never borrow this catalogue.
class CookedManifest {
public:
    static constexpr std::size_t maxBytes=4*1024*1024, maxObjectBytes=256*1024*1024;
    static std::shared_ptr<const CookedManifest> parse(std::span<const std::byte>);
    const auto& entries() const { return entries_; }
    // Adds all typed registrations and dependency edges atomically. IDs must be
    // new to the manager. Existing resource interests retain their identities.
    void mount(AssetManager&,const std::function<AssetLoader(const CookedAssetEntry&)>&) const;
    // Includes each requested root and transitive prerequisite once. Pass this
    // to AssetPreparation for scene readiness; unrelated chunks stay unloaded.
    std::vector<AssetId> closure(std::span<const AssetId> roots) const;
private:
    CookedManifest()=default;
    std::map<std::string,CookedAssetEntry,std::less<>> entries_;
};
}
