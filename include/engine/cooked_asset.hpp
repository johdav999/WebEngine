#pragma once
#include "engine/terrain.hpp"
#include <span>

namespace engine {
// Portable, typed packages of finished CPU resources. Writers take an immutable
// asset for the duration of the call. A terrain package contains one source patch
// and its prepared render geometry. Meshes retain their conventional LOD buffers.
std::vector<std::byte> saveCookedMesh(const Mesh&);
std::vector<std::byte> saveCookedTexture(const Texture&);
std::vector<std::byte> saveCookedTerrain(const TerrainAsset&);

// Load into detached ownership and throw on a wrong type, corrupt data, unknown
// version or exhausted aggregate allocation budget. No GPU or scene access.
std::shared_ptr<const Mesh> loadCookedMesh(std::span<const std::byte>,std::size_t maxAllocatedBytes=256*1024*1024);
std::shared_ptr<const Texture> loadCookedTexture(std::span<const std::byte>,std::size_t maxAllocatedBytes=256*1024*1024);
std::shared_ptr<const TerrainAsset> loadCookedTerrain(std::span<const std::byte>,std::size_t maxAllocatedBytes=256*1024*1024);
} // namespace engine
