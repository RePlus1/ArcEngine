#pragma once
#include <Arc/Scene/Scene.h>
#include <algorithm>
#include <vector>

namespace Arc::Editor
{
class SelectionService final
{
public:
    [[nodiscard]] const std::vector<Scene::Entity>& entities() const { return entities_; }
    [[nodiscard]] std::optional<Scene::Entity> primary() const {
        return entities_.empty() ? std::nullopt : std::optional(entities_.back());
    }
    bool set(const Scene::Scene& scene, std::vector<Scene::Entity> entities) {
        std::vector<Scene::Entity> unique;
        for (auto entity : entities) {
            if (!scene.isAlive(entity)) return false;
            if (std::find(unique.begin(), unique.end(), entity) == unique.end()) unique.push_back(entity);
        }
        entities_ = std::move(unique); return true;
    }
    void validate(const Scene::Scene& scene) { std::erase_if(entities_, [&](auto e) { return !scene.isAlive(e); }); }
    void clear() { entities_.clear(); }
private:
    std::vector<Scene::Entity> entities_;
};
}
