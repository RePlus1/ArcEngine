#pragma once
#include <Arc/Scene/Scene.h>
#include <filesystem>

namespace Arc::Scene
{
// A detached entity subtree. Instantiation remaps entity and parent IDs; asset IDs are unchanged.
struct Prefab final
{
    Scene scene;
    Entity root;
    // Collection roots organize a forest without parenting physical entities.
    bool collection = false;

    [[nodiscard]] static std::optional<Prefab> capture(const Scene& source, Entity root, std::string& error);
    [[nodiscard]] bool validate(std::string& error) const;
    [[nodiscard]] std::optional<Entity> instantiate(Scene& target, glm::vec2 position,
        std::string& error, bool preserveIds = false, Core::Uuid rootId = {}) const;
    [[nodiscard]] std::optional<Entity> instantiateSpatial(Scene& target, glm::vec3 position,
        std::string& error, bool preserveIds = false, Core::Uuid rootId = {}) const;
};

class PrefabSerializer final
{
public:
    [[nodiscard]] static std::string serialize(const Prefab& prefab);
    [[nodiscard]] static std::optional<Prefab> deserialize(std::string_view data, std::string& error);
    [[nodiscard]] static std::optional<Prefab> load(const std::filesystem::path& path, std::string& error);
    [[nodiscard]] static bool save(const Prefab& prefab, const std::filesystem::path& path, std::string& error);
};
}
