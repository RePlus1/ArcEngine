#pragma once
#include <Arc/Editor/EditorServices.h>
#include <Arc/Scene/Prefab.h>
#include <functional>

namespace Arc::Editor
{
inline constexpr std::size_t maxStrokePlacements = 128;
inline constexpr std::size_t maxBatchEntities = 2048;
struct LevelTransform final {
    glm::vec3 translation{0}, eulerDegrees{0}, scale{1};
    glm::bvec3 axes{true};
    bool local = false, individual = false;
    float grid = 0, angle = 0;
};
struct PrefabPlacement final {
    std::size_t prefab = 0;
    glm::vec3 position{0}, eulerDegrees{0}, scale{1};
};
struct BrushSettings final {
    float spacing = 1, rotationMin = 0, rotationMax = 0, scaleMin = 1, scaleMax = 1;
    std::uint32_t seed = 1;
    int plane = 0; // XY, XZ, YZ; rotation is about the plane normal.
    std::vector<float> weights;
};
[[nodiscard]] std::vector<Scene::Entity> selectionRoots(const Scene::Scene&, const std::vector<Scene::Entity>&);
[[nodiscard]] bool transformSelection(Scene::Scene&, const std::vector<Scene::Entity>&, const LevelTransform&, std::string&);
[[nodiscard]] bool arrangeSelection(Scene::Scene&, const std::vector<Scene::Entity>&, int axis, bool distribute, std::string&);
[[nodiscard]] bool duplicateSelection(Scene::Scene&, const std::vector<Scene::Entity>&, std::size_t count,
    glm::vec3 step, std::vector<Scene::Entity>& created, std::string&);
[[nodiscard]] std::optional<Scene::Prefab> selectionPrefab(const Scene::Scene&, const std::vector<Scene::Entity>&, std::string&);
[[nodiscard]] std::vector<PrefabPlacement> sampleBrush(const std::vector<glm::vec3>& path,
    const BrushSettings&, std::size_t prefabCount, std::string&);
[[nodiscard]] bool placePrefabs(Scene::Scene&, const std::vector<Scene::Prefab>&, const std::vector<PrefabPlacement>&,
    std::vector<Scene::Entity>& created, std::string&);
[[nodiscard]] bool eraseTargets(Scene::Scene&, const std::vector<Scene::Entity>& targets, std::string&);
using LevelMutation = std::function<bool(Scene::Scene&, std::vector<Scene::Entity>&, std::string&)>;
// All work is staged before a single history item is submitted. No partial notifications.
[[nodiscard]] bool executeLevelEdit(EditorServices&, std::string label, LevelMutation, std::string&);
}
