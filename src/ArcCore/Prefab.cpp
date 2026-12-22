#include <Arc/Scene/Prefab.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Core/AtomicFile.h>
#include "MigrationBackup.h"
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <tuple>
#include <limits>

namespace Arc::Scene
{
namespace
{
bool ordinaryTextFloat(float value)
{
    // Keep legacy stream parsing for underflow/overflow edge cases. These
    // values remain supported/rejected by exactly the original parser.
    const float magnitude=std::abs(value);
    return value==0 || (magnitude>=std::numeric_limits<float>::min()*2
        && magnitude<=std::numeric_limits<float>::max()/2);
}
bool ordinarySpatialText(const TransformComponent& transform)
{
    for(int i=0;i<3;++i)
        if(!ordinaryTextFloat(transform.translation[i])||!ordinaryTextFloat(transform.scale[i]))return false;
    const auto rotation=canonicalRotation(transform.rotation);
    for(int i=0;i<4;++i)if(!ordinaryTextFloat(rotation[i]))return false;
    return true;
}
void copyComponents(const Scene& source, Entity from, Scene& target, Entity to)
{
    target.getComponent<TransformComponent>(to) = source.getComponent<TransformComponent>(from);
    auto copy = [&]<typename Component>() {
        if (source.hasComponent<Component>(from))
            target.addComponent<Component>(to, source.getComponent<Component>(from));
    };
    copy.template operator()<CameraComponent>();
    copy.template operator()<SpriteComponent>();
    copy.template operator()<AnimatorComponent>();
    copy.template operator()<MeshRendererComponent>();
    copy.template operator()<SkeletonComponent>();
    copy.template operator()<BoneAttachmentComponent>();
    copy.template operator()<LightComponent>();
    copy.template operator()<ScriptComponent>();
    copy.template operator()<RigidBody2DComponent>();
    copy.template operator()<BoxCollider2DComponent>();
    copy.template operator()<RigidBody3DComponent>();
    copy.template operator()<Collider3DComponent>();
    copy.template operator()<CharacterControllerComponent>();
}
}
std::optional<Prefab> Prefab::capture(const Scene& source, Entity root, std::string& error)
{
    if (!source.isAlive(root)) { error = "Prefab root does not exist"; return {}; }
    std::set<Core::Uuid> included{root.id};
    bool changed = true;
    const auto entities = source.borrowEntities();
    while (changed)
    {
        changed = false;
        for (auto entity : entities)
        {
            const auto parent = source.getComponent<TransformComponent>(entity).parent;
            if (parent && included.contains(*parent)) changed |= included.emplace(entity.id).second;
        }
        if (included.size() > 1024) { error = "Prefab exceeds 1024 entities"; return {}; }
    }
    Prefab prefab{Scene(std::string(source.entityName(root))), root};
    static_cast<void>(prefab.scene.setPhysicsSettings(source.physicsSettings()));
    auto batch = prefab.scene.batchEntityChanges(included.size());
    for (auto entity : entities)
        if (included.contains(entity.id))
        {
            const auto copy = prefab.scene.createEntityWithId(entity.id, std::string(source.entityName(entity)));
            copyComponents(source, entity, prefab.scene, copy);
        }
    prefab.scene.getComponent<TransformComponent>(root).parent.reset();
    batch.finish();
    if (!prefab.validate(error)) return {};
    return prefab;
}
bool Prefab::validate(std::string& error) const
{
    if (!scene.isAlive(root) || scene.entityCount() > 1024)
    { error = "Prefab requires a valid root and at most 1024 entities"; return false; }
    // A new persistence schema must opt in after its component parity tests.
    bool spatialMeshOnly = SceneSerializer::currentVersion == 16;
    for (auto entity : scene.borrowEntities())
    {
        const auto& transform=scene.getComponent<TransformComponent>(entity);
        if (!validTransform(transform))
        { error = "Invalid prefab spatial Transform"; return false; }
        auto cursor = entity;
        std::set<Core::Uuid> visited;
        while (true)
        {
            if (!visited.emplace(cursor.id).second) { error = "Cyclic prefab hierarchy"; return false; }
            const auto parent = scene.getComponent<TransformComponent>(cursor).parent;
            if (!parent)
            {
                if (cursor != root && !collection) { error = "Prefab must contain exactly one root subtree"; return false; }
                break;
            }
            cursor = {*parent};
            if (!scene.isAlive(cursor)) { error = "Prefab parent is outside the subtree"; return false; }
        }
        // These typed components have no opaque/script persistence payload.
        // Validate their complete value contract directly. Keep the full legacy
        // roundtrip for every other component combination.
        spatialMeshOnly = spatialMeshOnly && ordinarySpatialText(transform)
            && !scene.hasComponent<AnimatorComponent>(entity)
            && !scene.hasComponent<CameraComponent>(entity)
            && !scene.hasComponent<SpriteComponent>(entity)
            && !scene.hasComponent<ScriptComponent>(entity)
            && !scene.hasComponent<RigidBody2DComponent>(entity)
            && !scene.hasComponent<BoxCollider2DComponent>(entity)
            && !scene.hasComponent<RigidBody3DComponent>(entity)
            && !scene.hasComponent<Collider3DComponent>(entity)
            && !scene.hasComponent<CharacterControllerComponent>(entity);
        if (scene.hasComponent<MeshRendererComponent>(entity)
            && !validMeshRenderer(scene.getComponent<MeshRendererComponent>(entity)))
            spatialMeshOnly = false;
        if (scene.hasComponent<SkeletonComponent>(entity)
            && !validSkeletonComponent(scene.getComponent<SkeletonComponent>(entity)))
        { error = "Invalid prefab Skeleton component"; return false; }
        if(scene.hasComponent<LightComponent>(entity) && !validLight(scene.getComponent<LightComponent>(entity)))
        {error="Invalid prefab lighting/material component";return false;}
    }
    const auto& physics=scene.physicsSettings();
    for(int i=0;i<3;++i)
        spatialMeshOnly=spatialMeshOnly&&ordinaryTextFloat(physics.box2DGravity[i])&&ordinaryTextFloat(physics.joltGravity[i]);
    if (!validPhysicsSettings(scene.physicsSettings())
        || (!spatialMeshOnly && !SceneSerializer::deserialize(SceneSerializer::serialize(scene))))
    { error = "Invalid prefab component data"; return false; }
    error.clear();
    return true;
}
std::optional<Entity> Prefab::instantiate(Scene& target, glm::vec2 position, std::string& error,
    bool preserveIds, Core::Uuid rootId) const
{
    if (!scene.isAlive(root)) { error = "Invalid prefab root"; return {}; }
    return instantiateSpatial(target, glm::vec3(position, scene.getComponent<TransformComponent>(root).translation.z),
        error, preserveIds, rootId);
}
std::optional<Entity> Prefab::instantiateSpatial(Scene& target, glm::vec3 position, std::string& error,
    bool preserveIds, Core::Uuid rootId) const
{
    if (!validate(error)) return {};
    if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
    { error = "Prefab position must be finite"; return {}; }
    std::map<Core::Uuid, Core::Uuid> remap;
    std::set<Core::Uuid> instanceIds;
    for (auto entity : scene.borrowEntities())
    {
        Core::Uuid id = preserveIds ? entity.id : Core::Uuid::generate();
        if (entity == root && rootId.isValid()) id = rootId;
        if (!instanceIds.emplace(id).second || target.isAlive({id})) { error = "Prefab instance UUID collides with an existing entity"; return {}; }
        remap.emplace(entity.id, id);
    }
    Scene candidate = target;
    auto batch = candidate.batchEntityChanges(scene.entityCount());
    for (auto entity : scene.borrowEntities())
    {
        const auto copy = candidate.createEntityWithId(remap.at(entity.id), std::string(scene.entityName(entity)));
        copyComponents(scene, entity, candidate, copy);
        if (candidate.hasComponent<MeshRendererComponent>(copy))
        {
            auto& owner = candidate.getComponent<MeshRendererComponent>(copy).skeletonOwner;
            if (const auto found = remap.find(owner); found != remap.end()) owner = found->second;
        }
        if (!preserveIds && candidate.hasComponent<ScriptComponent>(copy))
            for(auto* script:candidate.getComponent<ScriptComponent>(copy).instances())script->instanceId=Core::Uuid::generate();
        if (candidate.hasComponent<ScriptComponent>(copy))
            for (auto* script : candidate.getComponent<ScriptComponent>(copy).instances())
            for (auto& [name, value] : script->parameters)
                if (auto* reference = std::get_if<EntityReference>(&value))
                    if (const auto found = remap.find(reference->id); found != remap.end())
                        reference->id = found->second;
        auto& transform = candidate.getComponent<TransformComponent>(copy);
        if (transform.parent) transform.parent = remap.at(*transform.parent);
        else if(collection)transform.translation += position-scene.getComponent<TransformComponent>(root).translation;
        else transform.translation = position;
    }
    batch.finish();
    target = std::move(candidate);
    error.clear();
    return Entity{remap.at(root.id)};
}
std::string PrefabSerializer::serialize(const Prefab& prefab)
{
    return std::string(prefab.collection?"ARC_PREFAB 6\ncollection ":"ARC_PREFAB 5\nroot ") + prefab.root.id.toString() + "\n" + SceneSerializer::serialize(prefab.scene);
}
std::optional<Prefab> PrefabSerializer::deserialize(std::string_view data, std::string& error)
{
    if (data.size() > 4 * 1024 * 1024) { error = "Prefab exceeds 4 MiB"; return {}; }
    std::istringstream input{std::string(data)};
    std::string magic, tag, id;
    int version = 0;
    if (!(input >> magic >> version >> tag >> id) || magic != "ARC_PREFAB" || (version < 1 || version > 6) || (tag != "root" && !(version==6&&tag=="collection")))
    { error = "Invalid or unsupported prefab header"; return {}; }
    const auto root = Core::Uuid::parse(id);
    const std::string sceneText(std::istreambuf_iterator<char>{input}, {});
    auto loaded = SceneSerializer::deserialize(sceneText);
    if (!root || !loaded) { error = root ? loaded.message : "Invalid prefab root UUID"; return {}; }
    Prefab prefab{std::move(*loaded.scene), {*root},tag=="collection"};
    if (!prefab.validate(error)) return {};
    return prefab;
}
std::optional<Prefab> PrefabSerializer::load(const std::filesystem::path& path, std::string& error)
{
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size > 4 * 1024 * 1024) { error = "Prefab unavailable or exceeds 4 MiB"; return {}; }
    std::ifstream input(path, std::ios::binary);
    if (!input) { error = "Cannot open prefab"; return {}; }
    const std::string data(std::istreambuf_iterator<char>{input}, {});
    if (input.bad()) { error = "Cannot read prefab"; return {}; }
    return deserialize(data, error);
}
bool PrefabSerializer::save(const Prefab& prefab, const std::filesystem::path& path, std::string& error)
{
    if (!prefab.validate(error)) return false;
    try {
        const auto data = serialize(prefab);
        std::istringstream target(data);
        std::string targetMagic; int targetVersion = 0;
        target >> targetMagic >> targetVersion;
        if (std::filesystem::exists(path)) {
            std::ifstream old(path); std::string magic; int version=0;
            if (!(old >> magic >> version) || magic != "ARC_PREFAB" || version < 1 || version > 6)
            { error="Invalid existing prefab; refusing overwrite"; return false; }
            std::string tag, root, sceneMagic; unsigned sceneVersion = 0;
            if (!(old >> tag >> root >> sceneMagic >> sceneVersion) || sceneMagic != "ARC_SCENE"
                || sceneVersion < SceneSerializer::minimumVersion || sceneVersion > SceneSerializer::currentVersion)
            { error="Invalid existing prefab scene; refusing overwrite"; return false; }
            if (version < targetVersion || sceneVersion < SceneSerializer::currentVersion) {
                auto backup=path;
                const auto versions = "prefab v" + std::to_string(version) + " scene v" + std::to_string(sceneVersion)
                    + " -> prefab v" + std::to_string(targetVersion) + " scene v" + std::to_string(SceneSerializer::currentVersion);
                backup += version < 5 ? ".pre-v5" : ".pre-v" + std::to_string(version) + "-scene-v"
                    + std::to_string(sceneVersion) + "-to-v" + std::to_string(targetVersion) + "-scene-v"
                    + std::to_string(SceneSerializer::currentVersion);
                old.close();
                if (!Core::preserveMigrationOriginal(path, backup, versions, &error)) return false;
            }
        }
        return Core::writeTextFileAtomic(path, data, &error);
    } catch (const std::exception& e) { error=e.what(); return false; }
}
}
