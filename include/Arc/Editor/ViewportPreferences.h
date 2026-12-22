#pragma once

#include <Arc/Scene/Scene.h>
#include <Arc/Scene/ViewportFilter.h>
#include <filesystem>
#include <memory>
#include <span>

namespace Arc::Editor
{
enum class ViewportField { Visible, Pickable, Helpers };
enum class ViewportScope { Self, Subtree };

// One instance per open project. All methods run on the editor owner thread.
class ViewportPreferences {
public:
    // Pass project.settingsPath() and the old viewport/showEntityIcons preference.
    // Throws on unreadable/invalid files. Never overwrites malformed preferences.
    explicit ViewportPreferences(const std::filesystem::path& settings, bool legacyIcons = true);
    [[nodiscard]] bool enabled(Scene::ViewportHelper type) const { return defaults_.enabled(type); }
    void setEnabled(Scene::ViewportHelper type, bool enabled);
    void set(Core::Uuid sceneId, const Scene::Scene& scene, std::span<const Scene::Entity> entities,
             ViewportScope scope, ViewportField field, bool value);
    void resetScene(Core::Uuid sceneId);
    [[nodiscard]] std::shared_ptr<const Scene::ViewportFilter> resolve(
        Core::Uuid sceneId, const Scene::Scene& scene) const;
    [[nodiscard]] bool save(std::string* error = nullptr) const;

private:
    struct Rules { Scene::ViewportFlags self, subtree; };
    std::filesystem::path path_;
    Scene::ViewportFilter defaults_;
    std::map<Core::Uuid, std::map<Core::Uuid, Rules>> records_;
};
}
