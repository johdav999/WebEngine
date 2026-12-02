#include "engine/camera_component.hpp"
#include "engine/assets.hpp"
#include "engine/cooked_asset.hpp"
#include "engine/editor.hpp"
#include "engine/light_component.hpp"
#include "engine/mesh_component.hpp"
#include "engine/prefab_asset.hpp"
#include "engine/rigid_body_component.hpp"
#include "engine/scene_archive.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <type_traits>

namespace {
using namespace engine;
namespace fs = std::filesystem;
constexpr size_t maxPatchBytes = 16 << 20;
constexpr size_t maxOperations = 4096;
constexpr auto managedMeshTag = "webengine.scene-tool.mesh";
constexpr std::string_view assetTagPrefix = "webengine.scene-tool.asset:";

void require(bool condition, std::string_view message) {
    if (!condition) throw std::invalid_argument(std::string(message));
}

fs::path path(std::string_view utf8) {
    return fs::path(std::u8string(utf8.begin(), utf8.end()));
}

std::vector<std::byte> readFile(const fs::path& file, size_t limit) {
    std::ifstream input(file, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    require(size > 0 && static_cast<std::uintmax_t>(size) <= limit, "Missing, empty or oversized input");
    std::vector<std::byte> bytes(static_cast<size_t>(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), size))
        throw std::runtime_error("Input read failed");
    return bytes;
}

void json(std::ostream& out, std::string_view value) {
    constexpr std::string_view digits = "0123456789abcdef";
    out << '"';
    for (const unsigned char c : value) {
        if (c == '"' || c == '\\') out << '\\' << char(c);
        else if (c < 32) out << "\\u00" << digits[c >> 4] << digits[c & 15];
        else out << char(c);
    }
    out << '"';
}

void json(std::ostream& out, Vec3 value) {
    out << '[' << value.x << ',' << value.y << ',' << value.z << ']';
}

void json(std::ostream& out, const EditorValue& value) {
    std::visit([&](const auto& item) {
        if constexpr (std::is_same_v<std::decay_t<decltype(item)>, std::string>)
            json(out, std::string_view(item));
        else out << item;
    }, value);
}

void json(std::ostream& out, const Transform& transform) {
    out << "{\"position\":";
    json(out, transform.position);
    out << ",\"rotation\":";
    json(out, transform.rotation);
    out << ",\"scale\":";
    json(out, transform.scale);
    out << '}';
}

const char* propertyType(EditorPropertyType type) {
    switch (type) {
    case EditorPropertyType::Number: return "number";
    case EditorPropertyType::Boolean: return "boolean";
    case EditorPropertyType::Text: return "text";
    case EditorPropertyType::Choice: return "choice";
    }
    throw std::invalid_argument("Unknown editor property type");
}

void writeNode(std::ostream& out, const Node& node, const EditorSession& editor, bool properties) {
    const auto* component = dynamic_cast<const Component*>(&node);
    const auto* actor = dynamic_cast<const Actor*>(&node);
    out << "{\"id\":";
    json(out, std::string_view(node.savedId()));
    out << ",\"parent\":";
    if (node.parent()) json(out, std::string_view(node.parent()->savedId()));
    else out << "null";
    out << ",\"name\":";
    json(out, std::string_view(node.name));
    out << ",\"type\":";
    json(out, component ? component->typeName() : actor ? "Actor" : node.parent() ? "Node" : "Scene");
    out << ",\"enabled\":" << node.enabled << ",\"active\":" << node.isActiveInHierarchy()
        << ",\"transform\":";
    json(out, node.transform);
    if (actor) {
        out << ",\"tags\":[";
        bool comma = false;
        for (const auto& tag : actor->tags()) {
            if (comma) out << ',';
            comma = true;
            json(out, std::string_view(tag));
        }
        out << "],\"hasCollider\":" << actor->hasComponent<ColliderComponent>()
            << ",\"hasRigidBody\":" << actor->hasComponent<RigidBodyComponent>();
        const auto asset = std::find_if(actor->tags().begin(), actor->tags().end(),
            [](const auto& tag) { return tag.starts_with(assetTagPrefix); });
        if (asset != actor->tags().end()) {
            out << ",\"logicalAsset\":";
            json(out, std::string_view(*asset).substr(assetTagPrefix.size()));
        }
    }
    if (const auto* prefab = dynamic_cast<const PrefabInstanceComponent*>(&node)) {
        out << ",\"prefab\":{\"id\":";
        json(out, std::string_view(prefab->asset()->id()));
        out << ",\"revision\":" << prefab->asset()->revision() << ",\"bindings\":{";
        bool comma = false;
        for (const auto& binding : prefab->bindings()) {
            if (comma) out << ',';
            comma = true;
            json(out, std::string_view(binding.key));
            out << ':';
            json(out, std::string_view(binding.node));
        }
        out << "}}";
    }
    if (const auto* mesh = dynamic_cast<const MeshComponent*>(&node)) {
        out << ",\"mesh\":{\"present\":" << bool(mesh->mesh)
            << ",\"vertices\":" << (mesh->mesh ? mesh->mesh->vertices.size() : 0)
            << ",\"triangles\":" << (mesh->mesh ? mesh->mesh->indices.size() / 3 : 0)
            << ",\"materialOverrides\":"
            << std::count_if(mesh->materialOverrides.begin(), mesh->materialOverrides.end(),
                             [](const auto& value) { return value.has_value(); });
        if (properties && mesh->mesh) {
            const auto& bounds = mesh->mesh->localBounds();
            if (bounds.valid) {
                out << ",\"bounds\":{\"min\":";
                json(out, bounds.minimum);
                out << ",\"max\":";
                json(out, bounds.maximum);
                out << '}';
            }
            out << ",\"materials\":[";
            for (size_t slot = 0; slot < std::max<size_t>(1, mesh->mesh->materials.size()); ++slot) {
                if (slot) out << ',';
                const auto material = mesh->resolvedMaterial(slot);
                out << "{\"name\":";
                json(out, std::string_view(material.name));
                out << ",\"baseColor\":";
                json(out, material.baseColor);
                out << ",\"metallic\":" << material.metallic << ",\"roughness\":" << material.roughness << '}';
            }
            out << ']';
        }
        out << '}';
    }
    if (const auto* body = dynamic_cast<const RigidBodyComponent*>(&node))
        out << ",\"bodyRegistered\":" << body->hasBody();
    if (properties) {
        if (const auto* collider = dynamic_cast<const ColliderComponent*>(&node)) {
            const auto& shape = *collider->shape();
            out << ",\"collider\":{\"shape\":" << static_cast<unsigned>(shape.type())
                << ",\"triangles\":" << shape.indices().size() / 3;
            if (!shape.vertices().empty()) {
                auto low = shape.vertices().front(), high = low;
                for (const auto point : shape.vertices()) {
                    low = {std::min(low.x, point.x), std::min(low.y, point.y), std::min(low.z, point.z)};
                    high = {std::max(high.x, point.x), std::max(high.y, point.y), std::max(high.z, point.z)};
                }
                out << ",\"bounds\":{\"min\":";
                json(out, low);
                out << ",\"max\":";
                json(out, high);
                out << '}';
            }
            out << '}';
        }
    }
    if (properties) {
        out << ",\"readOnlyReason\":";
        json(out, std::string_view(editor.propertyReadOnlyReason(node)));
        out << ",\"properties\":{";
        bool comma = false;
        for (const auto& info : EditorPropertyRegistry::builtins()->describe(node)) {
            if (comma) out << ',';
            comma = true;
            json(out, std::string_view(info.key));
            out << ":{\"type\":";
            json(out, std::string_view(propertyType(info.type)));
            out << ",\"value\":";
            json(out, info.value);
            if (info.type == EditorPropertyType::Number)
                out << ",\"min\":" << info.minimum << ",\"max\":" << info.maximum;
            if (info.type == EditorPropertyType::Choice) {
                out << ",\"choices\":[";
                bool next = false;
                for (const auto& choice : info.choices) {
                    if (next) out << ',';
                    next = true;
                    json(out, std::string_view(choice));
                }
                out << ']';
            }
            out << '}';
        }
        out << '}';
    }
    out << '}';
}

Node& find(Scene& scene, const std::string& id) {
    auto* result = scene.findSavedNode(id);
    if (!result) throw std::invalid_argument("Unknown saved node ID: " + id);
    return *result;
}

void writeDocument(SceneDocument& doc, std::string_view focus) {
    auto& scene = *doc.scene;
    EditorSession editor(scene, 128, &doc.assets);
    std::cout << "{\"version\":1,\"views\":[";
    bool comma = false;
    for (const auto& view : doc.views) {
        if (comma) std::cout << ',';
        comma = true;
        json(std::cout, std::string_view(view.camera->savedId()));
    }
    std::cout << "],\"nodes\":[";
    if (!focus.empty()) {
        writeNode(std::cout, find(scene, std::string(focus)), editor, true);
    } else {
        comma = false;
        // Include disabled nodes, which are not visited by Scene::visit.
        const auto walk = [&](auto&& self, const Node& node) -> void {
            if (node.archiveTransient()) return;
            if (comma) std::cout << ',';
            comma = true;
            writeNode(std::cout, node, editor, false);
            for (const auto& child : node.children()) self(self, *child);
        };
        walk(walk, scene);
    }
    std::cout << "]}\n";
}

void save(const fs::path& output, const SceneDocument& doc) {
    SceneArchive::saveFile(output, *doc.scene, doc.views, doc.assets, doc.applicationData);
}

SceneDocument starter() {
    SceneDocument doc;
    doc.scene = std::make_unique<Scene>("Scene workbench");
    auto& scene = *doc.scene;
    scene.setSavedId("scene");
    scene.ambient = {0.4f, 0.42f, 0.47f};
    auto& ground = scene.spawn("Ground");
    ground.setSavedId("ground");
    auto& floor = ground.addComponent<MeshComponent>("Ground surface", Mesh::plane(120));
    floor.setSavedId("ground.mesh");
    floor.color = {.38f, .43f, .42f};
    auto& collider = ground.addComponent<ColliderComponent>("Ground collision", CollisionShape::box({60, .25f, 60}));
    collider.setSavedId("ground.collider");
    collider.transform.position.y = -.25f;
    RigidBodySettings body;
    body.motion = BodyMotion::Static;
    ground.addComponent<RigidBodyComponent>("Ground body", body).setSavedId("ground.body");
    auto& sun = scene.addChild<LightComponent>("Sun", LightType::Directional);
    sun.setSavedId("sun");
    sun.direction = {-.7f, -1, -.3f};
    auto& primary = scene.addChild<CameraComponent>("Overview");
    primary.setSavedId("camera");
    primary.transform.position = {10, 9, -13};
    primary.setPerspective(pi / 3, .1f, 180);
    primary.lookAt({0, 0, 0});
    auto& detail = scene.addChild<CameraComponent>("Detail");
    detail.setSavedId("camera.detail");
    detail.transform.position = {-3, 2, -5};
    detail.setPerspective(pi / 3, .1f, 180);
    detail.lookAt({0, .5f, 0});
    doc.views.push_back({&primary});
    scene.synchronize();
    return doc;
}

int digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    throw std::invalid_argument("Invalid encoded operation field");
}

std::string unhex(std::string_view encoded) {
    require(encoded.size() % 2 == 0, "Invalid encoded operation field");
    std::string result;
    result.reserve(encoded.size() / 2);
    for (size_t i = 0; i < encoded.size(); i += 2)
        result += static_cast<char>(digit(encoded[i]) * 16 + digit(encoded[i + 1]));
    return result;
}

std::vector<std::string> readOperation(std::string_view line) {
    std::vector<std::string> fields;
    size_t start = 0;
    for (size_t i = 0; i <= line.size(); ++i) {
        if (i != line.size() && line[i] != '\t') continue;
        const auto field = line.substr(start, i - start);
        fields.push_back(fields.empty() ? std::string(field) : unhex(field));
        start = i + 1;
    }
    return fields;
}

template<class T> T number(std::string_view value) {
    T result{};
    const auto* end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, result);
    require(parsed.ec == std::errc{} && parsed.ptr == end && std::isfinite(result),
            "Invalid finite number");
    return result;
}

Vec3 vector(std::string_view value) {
    const auto first = value.find(',');
    const auto second = first == value.npos ? value.npos : value.find(',', first + 1);
    require(second != value.npos, "Expected three vector values");
    return {number<float>(value.substr(0, first)),
            number<float>(value.substr(first + 1, second - first - 1)),
            number<float>(value.substr(second + 1))};
}

Transform transform(Transform base, std::span<const std::string> fields) {
    if (!fields[0].empty()) base.position = vector(fields[0]);
    if (!fields[1].empty()) base.rotation = vector(fields[1]);
    if (!fields[2].empty()) base.scale = vector(fields[2]);
    require(std::abs(base.scale.x) >= 1e-6f && std::abs(base.scale.y) >= 1e-6f
                && std::abs(base.scale.z) >= 1e-6f, "Transform scale must be nonzero");
    return base;
}

EditorValue property(std::string_view type, std::string_view value) {
    if (type == "number") return number<double>(value);
    if (type == "text") return std::string(value);
    require(type == "boolean" && (value == "true" || value == "false"), "Invalid property type or value");
    return value == "true";
}

void checkStaticMesh(const Mesh& mesh) {
    require(!mesh.skeleton && mesh.skin.empty() && mesh.morphTargets.empty(),
            "Scene tool mesh placement and rebind require a static mesh");
    require(!mesh.vertices.empty() && !mesh.indices.empty(), "Mesh must have drawable geometry");
}

struct MeshInputs {
    std::map<fs::path, std::shared_ptr<const Mesh>> meshes;
    std::map<std::shared_ptr<const Mesh>, std::shared_ptr<const CollisionShape>> shapes;

    std::shared_ptr<const Mesh> load(const std::string& filename) {
        const auto file = fs::canonical(path(filename));
        if (const auto cached = meshes.find(file); cached != meshes.end()) return cached->second;
        auto mesh = loadCookedMesh(readFile(file, 256u << 20));
        checkStaticMesh(*mesh);
        meshes.emplace(file, mesh);
        return mesh;
    }

    std::shared_ptr<const CollisionShape> staticShape(const std::shared_ptr<const Mesh>& mesh) {
        if (const auto found = shapes.find(mesh); found != shapes.end()) return found->second;
        std::vector<Vec3> positions;
        positions.reserve(mesh->vertices.size());
        for (const auto& vertex : mesh->vertices) positions.push_back(vertex.position);
        auto shape = CollisionShape::triangleMesh(positions, mesh->indices);
        shapes.emplace(mesh, shape);
        return shape;
    }
};

void configureCollision(Actor& actor, const std::shared_ptr<const Mesh>& mesh,
                        std::string_view policy, MeshInputs& inputs) {
    auto* colliderNode = actor.findSavedNode(actor.savedId() + ".collider");
    auto* bodyNode = actor.findSavedNode(actor.savedId() + ".body");
    auto* collider = dynamic_cast<ColliderComponent*>(colliderNode);
    auto* body = dynamic_cast<RigidBodyComponent*>(bodyNode);
    require(bool(colliderNode) == bool(collider) && bool(bodyNode) == bool(body)
                && bool(collider) == bool(body), "Managed collision IDs are inconsistent");
    if (collider) {
        require(collider->parent() == &actor && body->parent() == &actor &&
                    collider->children().empty() && body->children().empty() &&
                    body->settings().motion == BodyMotion::Static,
                "Managed collision components were structurally changed");
    }
    if (policy.empty() && !collider) return;
    if (policy == "none") {
        if (body) {
            require(actor.getComponents<ColliderComponent>().size() == 1,
                    "Cannot remove managed body while other colliders use it");
            actor.removeComponent(*body);
            actor.removeComponent(*collider);
            if (actor.scene()) actor.scene()->flushPendingDestroy();
        }
        return;
    }
    require(policy.empty() || policy == "static-mesh", "Unknown collision policy");
    auto shape = inputs.staticShape(mesh);
    if (collider) {
        require(collider->shape()->triangleSurfaces().empty(),
                "Replacement would lose independently authored triangle surfaces");
        if (collider->shape()->surface()) shape = shape->withSurfaces(collider->shape()->surface());
        collider->setShape(std::move(shape));
        return;
    }
    require(!actor.hasComponent<ColliderComponent>() && !actor.hasComponent<RigidBodyComponent>(),
            "Actor already has independent collision components");
    auto nextCollider = std::make_unique<ColliderComponent>("Mesh collision", std::move(shape));
    nextCollider->setSavedId(actor.savedId() + ".collider");
    actor.adoptChild(std::move(nextCollider));
    RigidBodySettings settings;
    settings.motion = BodyMotion::Static;
    auto nextBody = std::make_unique<RigidBodyComponent>("Static body", settings);
    nextBody->setSavedId(actor.savedId() + ".body");
    actor.adoptChild(std::move(nextBody));
}

bool managedPart(const Component& component) {
    const auto* owner = component.owner();
    return owner && owner->hasTag(managedMeshTag) && component.parent() == owner &&
           (component.savedId() == owner->savedId() + ".mesh" ||
            component.savedId() == owner->savedId() + ".collider" ||
            component.savedId() == owner->savedId() + ".body");
}

std::string assetTag(const std::string& id) {
    return std::string(assetTagPrefix) + AssetId(id).value();
}

std::vector<PrefabBinding> prefabIdentities(const PrefabAsset& prefab, const std::string& id) {
    std::vector<PrefabBinding> bindings;
    const auto& root = prefab.definition();
    const auto add = [&](const std::string& key) {
        if (std::none_of(bindings.begin(), bindings.end(), [&](const auto& binding) { return binding.key == key; })) {
            auto saved = key == root.savedId() ? id : id + ":" + key;
            if (root.hasTag(managedMeshTag) && (key == root.savedId() + ".mesh" ||
                key == root.savedId() + ".collider" || key == root.savedId() + ".body"))
                saved = id + key.substr(root.savedId().size());
            require(Node::validSavedId(saved), "Prefab placement ID and definition key are too long together");
            bindings.push_back({key, saved});
        }
    };
    const auto walk = [&](auto&& self, const Node& node) -> void {
        add(node.savedId());
        if (const auto* nested = dynamic_cast<const PrefabInstanceComponent*>(&node))
            for (const auto& binding : nested->bindings()) add(binding.node);
        for (const auto& child : node.children()) self(self, *child);
    };
    walk(walk, prefab.definition());
    return bindings;
}

Node& apply(Scene& scene, EditorSession& editor, MeshInputs& inputs,
            const std::vector<std::string>& fields) {
    const auto& op = fields[0];
    require(fields.size() >= 2 && Node::validSavedId(fields[1]), "Invalid operation saved ID");
    const auto& id = fields[1];
    if (op == "add_actor" || op == "place_mesh" || op == "place_prefab") {
        require(fields.size() == (op == "add_actor" ? 7 : op == "place_mesh" ? 10 : 8),
                "Incorrect placement arguments");
        const auto& parentId = fields[2];
        auto& parent = parentId.empty() ? scene : find(scene, parentId);
        require(&parent == &scene || editor.readOnlyReason(parent).empty(), "Placement parent is read-only");
        require(!scene.findSavedNode(id), "Placement ID is already in use");
        const auto& label = fields[3];
        std::unique_ptr<Actor> next;
        if (op == "place_prefab") {
            auto asset = PrefabAssetArchive::load(readFile(path(fields[7]), 64u << 20));
            next = asset->instantiate(prefabIdentities(*asset, id));
            auto* link = next->getComponent<PrefabInstanceComponent>();
            for (const auto& child : next->children())
                if (auto* candidate = dynamic_cast<PrefabInstanceComponent*>(child.get())) link = candidate;
            require(link != nullptr, "Prefab root link is missing");
            link->setSavedId(id + ".prefab");
        } else {
            next = std::make_unique<Actor>(id);
            next->setSavedId(id);
        }
        if (!label.empty()) next->name = label;
        next->setLocalTransform(transform(next->transform, std::span(fields).subspan(4, 3)));
        if (op == "place_mesh") {
            auto mesh = inputs.load(fields[7]);
            auto& visual = next->addComponent<MeshComponent>("Mesh", mesh);
            visual.setSavedId(id + ".mesh");
            visual.color = {1, 1, 1};
            next->addTag(managedMeshTag);
            if (!fields[9].empty()) next->addTag(assetTag(fields[9]));
            configureCollision(*next, mesh, fields[8], inputs);
        }
        return parent.adoptChild(std::move(next));
    }

    auto& target = find(scene, id);
    require(editor.select(id), "Requested node is unavailable to the editor");
    if (op == "set_property") {
        require(fields.size() == 5, "Incorrect property arguments");
        require(editor.propertyReadOnlyReason(target).empty(), "Node properties are read-only");
        const auto value = property(fields[3], fields[4]);
        const auto* definition = EditorPropertyRegistry::builtins()->find(fields[2], target);
        require(definition != nullptr, "Unknown property for this node type");
        EditorPropertyRegistry::validate(definition->info, value);
        if (definition->get(target) != value)
            require(editor.setProperty(fields[2], value), "Property change was rejected");
    } else if (op == "set_transform") {
        require(fields.size() == 5, "Incorrect transform arguments");
        require(editor.readOnlyReason(target).empty(), "Transform is read-only");
        if (const auto* component = dynamic_cast<const Component*>(&target); component && managedPart(*component))
            throw std::invalid_argument("Transform the managed mesh's actor to keep collision aligned");
        const auto after = transform(target.transform, std::span(fields).subspan(2, 3));
        if (after.matrix().m != target.transform.matrix().m)
            require(editor.setTransform(after), "Transform change was rejected");
    } else if (op == "reparent") {
        require(fields.size() == 4 && (fields[3] == "world" || fields[3] == "local"),
                "Incorrect reparent arguments");
        if (const auto* component = dynamic_cast<const Component*>(&target); component && managedPart(*component))
            throw std::invalid_argument("Reparent the managed mesh's actor to keep collision aligned");
        require(editor.reparentSelected(fields[2], fields[3] == "world" ?
                    ReparentMode::KeepWorld : ReparentMode::KeepLocal), "Reparent was rejected");
    } else if (op == "rebind_mesh") {
        require(fields.size() == 4 && editor.propertyReadOnlyReason(target).empty(),
                "Incorrect mesh rebind arguments or read-only target");
        auto* visual = dynamic_cast<MeshComponent*>(&target);
        require(visual && typeid(*visual) == typeid(MeshComponent) && visual->mesh,
                "Rebind requires an ordinary bound mesh component");
        checkStaticMesh(*visual->mesh);
        auto mesh = inputs.load(fields[2]);
        const auto slots = std::max<size_t>(1, mesh->materials.size());
        for (size_t slot = slots; slot < visual->materialOverrides.size(); ++slot)
            require(!visual->materialOverrides[slot], "Replacement would lose a material override");
        for (size_t slot = 0; slot < std::min(visual->materialOverrides.size(), visual->mesh->materials.size()); ++slot)
            if (visual->materialOverrides[slot] && slot < mesh->materials.size())
                require(visual->mesh->materials[slot]->name == mesh->materials[slot]->name,
                        "Replacement would move a material override to a different slot");
        auto* owner = visual->owner();
        const bool managed = managedPart(*visual);
        require(managed || fields[3].empty(), "Collision editing requires a tool-managed mesh placement");
        if (managed) {
            require(visual->transform.matrix().m == Mat4::identity().m,
                    "Managed mesh local transform must match its collision");
            configureCollision(*owner, mesh, fields[3], inputs);
        }
        visual->mesh = std::move(mesh);
        visual->resetMorphWeights();
    } else {
        throw std::invalid_argument("Unknown operation: " + op);
    }
    return target;
}

void writeChange(std::ostream& log, Scene& scene, EditorSession& editor, MeshInputs& inputs,
                 const std::vector<std::string>& fields) {
    log << "\"before\":";
    if (auto* existing = scene.findSavedNode(fields[1])) writeNode(log, *existing, editor, true);
    else log << "null";
    auto& result = apply(scene, editor, inputs, fields);
    log << ",\"after\":";
    writeNode(log, result, editor, true);
}

void writeAssetChanges(std::ostream& log, Scene& scene, EditorSession& editor, MeshInputs& inputs,
                       const std::vector<std::string>& fields, size_t& edits) {
    require(fields.size() == 4, "Incorrect logical asset rebind arguments");
    auto actors = scene.findActorsWithTag(assetTag(fields[1]));
    require(!actors.empty(), "Logical asset has no placements in this scene");
    require(actors.size() <= maxOperations - edits, "Expanded scene operation limit exceeded");
    edits += actors.size();
    std::sort(actors.begin(), actors.end(), [](const auto* left, const auto* right) {
        return left->savedId() < right->savedId();
    });
    log << "\"asset\":";
    json(log, std::string_view(fields[1]));
    log << ",\"placements\":[";
    bool comma = false;
    for (auto* actor : actors) {
        const auto meshId = actor->savedId() + ".mesh";
        auto* visual = dynamic_cast<MeshComponent*>(actor->findSavedNode(meshId));
        require(visual && managedPart(*visual), "Tagged placement has no managed mesh component");
        if (comma) log << ',';
        comma = true;
        log << '{';
        try {
            writeChange(log, scene, editor, inputs, {"rebind_mesh", meshId, fields[2], fields[3]});
        } catch (const std::exception& error) {
            throw std::invalid_argument(meshId + ": " + error.what());
        }
        log << '}';
    }
    log << ']';
}

void applyPatch(SceneDocument& doc, const fs::path& protocol, const fs::path& output) {
    EditorSession editor(*doc.scene, 128, &doc.assets);
    MeshInputs inputs;
    const auto bytes = readFile(protocol, maxPatchBytes);
    std::istringstream stream(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    std::ostringstream log;
    log << std::boolalpha << std::setprecision(17) << "{\"version\":1,\"operations\":[";
    size_t index = 0, edits = 0;
    std::string line;
    while (std::getline(stream, line)) {
        try {
            require(++index <= maxOperations, "Too many scene operations");
            const auto fields = readOperation(line);
            require(fields.size() >= 2, "Missing operation target");
            if (index != 1) log << ',';
            log << "{\"op\":";
            json(log, std::string_view(fields[0]));
            log << ',';
            if (fields[0] == "rebind_asset")
                writeAssetChanges(log, *doc.scene, editor, inputs, fields, edits);
            else {
                require(++edits <= maxOperations, "Expanded scene operation limit exceeded");
                writeChange(log, *doc.scene, editor, inputs, fields);
            }
            log << '}';
        } catch (const std::exception& error) {
            throw std::invalid_argument("Operation " + std::to_string(index) + ": " + error.what());
        }
    }
    require(index != 0, "The scene patch is empty");
    doc.scene->synchronize();
    save(output, doc);
    SceneArchive::loadFile(output);
    log << "]}\n";
    std::cout << log.str();
}

void capturePrefab(SceneDocument& doc, const std::string& id, const fs::path& output) {
    auto* actor = dynamic_cast<Actor*>(&find(*doc.scene, id));
    require(actor != nullptr, "Prefab source must be an actor");
    const auto asset = PrefabAsset::capture(*actor, actor->name, id);
    const auto bytes = PrefabAssetArchive::save(asset);
    PrefabAssetArchive::load(bytes);
    std::ofstream stream(output, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    stream.close();
    if (!stream) throw std::runtime_error("Prefab write failed");
    std::cout << "{\"version\":1,\"id\":";
    json(std::cout, std::string_view(id));
    std::cout << "}\n";
}

int run(std::span<const std::string> args) {
    std::cout << std::boolalpha << std::setprecision(17);
    require(args.size() >= 2, "Expected scene_tool command and input/output path");
    const auto& op = args[0];
    if (op == "new" && args.size() == 2) {
        auto doc = starter();
        save(path(args[1]), doc);
        SceneArchive::loadFile(path(args[1]));
        std::cout << "{\"version\":1,\"created\":true}\n";
        return 0;
    }
    auto doc = SceneArchive::loadFile(path(args[1]));
    if (op == "inspect" && (args.size() == 2 || args.size() == 3)) {
        writeDocument(doc, args.size() == 3 ? args[2] : "");
    } else if (op == "validate" && args.size() == 2) {
        doc.scene->synchronize();
        std::cout << "{\"version\":1,\"valid\":true}\n";
    } else if (op == "apply" && args.size() == 4) {
        applyPatch(doc, path(args[2]), path(args[3]));
    } else if (op == "capture-prefab" && args.size() == 4) {
        capturePrefab(doc, args[2], path(args[3]));
    } else {
        throw std::invalid_argument("Unknown scene tool command or incorrect arguments");
    }
    return 0;
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    try {
        std::vector<std::string> args;
        for (int i = 1; i < argc; ++i) {
            const auto value = fs::path(argv[i]).u8string();
            args.emplace_back(value.begin(), value.end());
        }
        return run(args);
    } catch (const std::exception& error) {
        std::cerr << "scene_tool: " << error.what() << '\n';
        return 1;
    }
}
