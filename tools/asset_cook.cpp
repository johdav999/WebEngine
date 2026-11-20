// Host-side single-object compiler used by cook_assets.py. All outputs are staged.
#include "engine/cooked_asset.hpp"
#include "engine/glb_importer.hpp"
#include "engine/mesh_optimizer.hpp"
#include "engine/terrain_paging.hpp"
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
namespace fs = std::filesystem;
using namespace engine;
constexpr size_t maxSource = 32u << 20;
constexpr size_t maxPayload = 256u << 20;

std::vector<std::byte> readFile(const fs::path& path, size_t limit) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    auto size = file.tellg();
    if (size <= 0 || static_cast<std::uintmax_t>(size) > limit)
        throw std::runtime_error("Missing, empty or oversized file: " + path.string());
    std::vector<std::byte> bytes(static_cast<size_t>(size));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), size))
        throw std::runtime_error("Read failed: " + path.string());
    return bytes;
}

void writeFile(const fs::path& path, std::span<const std::byte> bytes) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out) throw std::runtime_error("Write failed: " + path.string());
}

template<class T> T number(std::string_view text) {
    T value{};
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(static_cast<double>(value)))
        throw std::invalid_argument("Invalid number: " + std::string(text));
    return value;
}

enum class MaterialFactor { BaseColor, Roughness, Metallic };

struct MaterialEdit {
    std::size_t slot;
    MaterialFactor factor;
    Vec3 value;
};

struct MeshSettings {
    std::string_view lods;
    float scale = 1;
    bool zUp = false;
    bool staticCollision = false;
    std::vector<MaterialEdit> materials;
};

MeshSettings meshSettings(std::span<char* const> args) {
    std::size_t cursor = 0;
    auto next = [&]() -> std::string_view {
        if (cursor == args.size()) throw std::invalid_argument("Missing mesh setting value");
        return args[cursor++];
    };
    auto factor = [&]() {
        const auto value = number<float>(next());
        if (value < 0 || value > 1) throw std::invalid_argument("Invalid material factor");
        return value;
    };
    MeshSettings result;
    result.lods = next();
    if (result.lods != "auto" && result.lods != "on" && result.lods != "off")
        throw std::invalid_argument("Unknown mesh LOD setting");
    while (cursor < args.size()) {
        const auto option = next();
        if (option == "--scale") {
            result.scale = number<float>(next());
            if (result.scale < 0.000001f || result.scale > 1000000.f)
                throw std::invalid_argument("Mesh scale out of range");
        } else if (option == "--axes") {
            const auto axes = next();
            if (axes != "z-up" && axes != "gltf") throw std::invalid_argument("Unknown mesh axes");
            result.zUp = axes == "z-up";
        } else if (option == "--collision") {
            const auto collision = next();
            if (collision != "static-mesh" && collision != "none")
                throw std::invalid_argument("Unknown mesh collision policy");
            result.staticCollision = collision == "static-mesh";
        } else if (option == "--baseColor") {
            result.materials.push_back({number<std::size_t>(next()), MaterialFactor::BaseColor,
                                        {factor(), factor(), factor()}});
        } else if (option == "--roughness") {
            result.materials.push_back({number<std::size_t>(next()), MaterialFactor::Roughness, {factor()}});
        } else if (option == "--metallic") {
            result.materials.push_back({number<std::size_t>(next()), MaterialFactor::Metallic, {factor()}});
        } else {
            throw std::invalid_argument("Unknown mesh setting: " + std::string(option));
        }
    }
    return result;
}

void prepareGeometry(Mesh& mesh, const MeshSettings& settings) {
    const auto yUp = [](Vec3 value) { return Vec3{value.x, value.z, -value.y}; };
    for (auto& vertex : mesh.vertices) {
        if (settings.zUp) {
            vertex.position = yUp(vertex.position);
            vertex.normal = yUp(vertex.normal);
            const auto tangent = yUp({vertex.tangent[0], vertex.tangent[1], vertex.tangent[2]});
            vertex.tangent = {tangent.x, tangent.y, tangent.z, vertex.tangent[3]};
        }
        vertex.position = vertex.position * settings.scale;
    }
    mesh.invalidateBounds();
}

void applyMaterialEdits(Mesh& mesh, const std::vector<MaterialEdit>& edits) {
    for (const auto& edit : edits) {
        if (edit.slot >= mesh.materials.size() || !mesh.materials[edit.slot])
            throw std::invalid_argument("Mesh material slot does not exist: " + std::to_string(edit.slot));
        auto material = std::make_shared<Material>(*mesh.materials[edit.slot]);
        switch (edit.factor) {
            case MaterialFactor::BaseColor: material->baseColor = edit.value; break;
            case MaterialFactor::Roughness: material->roughness = edit.value.x; break;
            case MaterialFactor::Metallic: material->metallic = edit.value.x; break;
        }
        material->validate();
        mesh.materials[edit.slot] = std::move(material);
    }
}

// The resolver records the exact bytes consumed, including decoded URI names.
// Repeated references to a path use the same snapshot throughout one import.
std::vector<std::byte> mesh(const fs::path& source, const fs::path& root,
                           const fs::path& snapshots, const MeshSettings& settings) {
    GlbImportOptions options;
    options.resolveTexture = [&](std::string_view uri) {
        const fs::path relative{std::u8string(uri.begin(), uri.end())};
        if (relative.empty() || relative.has_root_path() || uri.find(':') != uri.npos ||
            uri.find('\\') != uri.npos)
            throw std::invalid_argument("Expected a relative companion path");
        for (const auto& part : relative)
            if (part == "..") throw std::invalid_argument("Companion path escapes model directory");
        const auto resolved = fs::canonical(root / relative);
        const auto confined = resolved.lexically_relative(root);
        if (confined.empty() || *confined.begin() == "..")
            throw std::invalid_argument("Companion path escapes model directory");
        const auto snapshot = snapshots / relative.lexically_normal();
        if (fs::exists(snapshot)) return readFile(snapshot, maxSource);
        auto bytes = readFile(resolved, maxSource);
        fs::create_directories(snapshot.parent_path());
        writeFile(snapshot, bytes);
        return bytes;
    };
    const auto imported = GlbImporter::loadMemory(readFile(source, maxSource), options);
    const bool isStatic = !imported->skeleton && imported->skin.empty() && imported->morphTargets.empty();
    const bool geometryEdit = settings.zUp || settings.scale != 1;
    if (!isStatic && (geometryEdit || settings.staticCollision || settings.lods == "on"))
        throw std::invalid_argument("Mesh scale, axis conversion, static collision and forced LODs require static geometry");
    const bool generateLods = isStatic && settings.lods != "off";
    if (!geometryEdit && settings.materials.empty() && !generateLods) return saveCookedMesh(*imported);
    Mesh prepared = *imported;
    if (geometryEdit) prepareGeometry(prepared, settings);
    applyMaterialEdits(prepared, settings.materials);
    if (generateLods) MeshOptimizer::generateLods(prepared);
    return saveCookedMesh(prepared);
}

TerrainPage heightPage(std::span<const std::byte> source, char** args) {
    const auto image = Texture::loadMemory(source);
    TerrainPage result;
    auto& layout = result.layout;
    layout.samplesX = image->width;
    layout.samplesZ = image->height;
    result.page = number<uint32_t>(args[0]);
    layout.chunkCells = number<uint32_t>(args[1]);
    const auto low = number<float>(args[2]), high = number<float>(args[3]);
    if (low > high || low < -1000000 || high > 1000000)
        throw std::invalid_argument("Invalid heightmap range");
    layout.spacing = {number<float>(args[4]), number<float>(args[5])};
    layout.textureMeters = number<float>(args[6]);
    layout.lodLevels = number<uint32_t>(args[7]);
    const auto region = layout.region(result.page);
    const auto [width, height] = layout.dimensions(result.page);
    result.heights.reserve(size_t(width) * height);
    for (uint32_t z = 0; z < height; ++z) {
        for (uint32_t x = 0; x < width; ++x) {
            const auto i = size_t(z + region.offsetZ) * image->width + x + region.offsetX;
            result.heights.push_back(low + (high - low) * (image->pixels[i * 4] / 255.f));
        }
    }
    return result;
}

void validate(std::string_view kind, std::span<const std::byte> payload) {
    if (payload.empty() || payload.size() > maxPayload)
        throw std::runtime_error("Payload exceeds package size limit");
    if (kind == "mesh") loadCookedMesh(payload);
    else if (kind == "texture") loadCookedTexture(payload);
    else if (kind == "terrain") loadCookedTerrain(payload);
    else throw std::invalid_argument("Unknown cooked asset kind");
}
}

int main(int argc, char** argv) try {
    if (argc == 4 && std::string_view(argv[1]) == "validate") {
        validate(argv[2], readFile(argv[3], maxPayload));
        return 0;
    }
    if (argc < 4) throw std::invalid_argument("Expected kind, source and output (use cook_assets.py)");
    const std::string_view kind = argv[1];
    std::vector<std::byte> bytes;
    if (kind == "mesh" && argc >= 7) {
        const auto settings = meshSettings({argv + 6, static_cast<std::size_t>(argc - 6)});
        bytes = mesh(argv[2], fs::canonical(argv[4]), argv[5], settings);
    } else if (kind == "texture" && argc == 4) {
        bytes = saveCookedTexture(*Texture::loadMemory(readFile(argv[2], maxSource)));
    } else if (kind == "terrain" && argc >= 5) {
        const auto input = readFile(argv[2], maxSource);
        TerrainPage page;
        if (std::string_view(argv[4]) == "page" && argc == 5)
            page = decodeTerrainPage(input);
        else if (std::string_view(argv[4]) == "heightmap" && argc == 13)
            page = heightPage(input, argv + 5);
        else throw std::invalid_argument("Invalid terrain settings");
        auto material = std::make_shared<Material>(*Material::standard());
        material->layers.enabled = !page.weights.empty();
        bytes = saveCookedTerrain(*generateTerrainPage(page, material)->asset);
    } else throw std::invalid_argument("Invalid cooker command");
    writeFile(argv[3], bytes);
    // Validate the closed staging file the recipe driver will publish.
    // Release the writer's buffer before hydrating large mip chains.
    std::vector<std::byte>().swap(bytes);
    validate(kind, readFile(argv[3], maxPayload));
    return 0;
} catch (const std::exception& error) {
    std::cerr << "asset_cook: " << error.what() << '\n';
    return 1;
}
