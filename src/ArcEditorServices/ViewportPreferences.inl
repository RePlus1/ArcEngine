#include <Arc/Editor/ViewportPreferences.h>
#include <fstream>

namespace Arc::Editor
{
namespace
{
constexpr std::array viewportNames{"cameraIcon", "cameraFrustum", "lightIcon", "lightRange",
    "meshBounds", "spriteBorder", "collider", "skeleton", "guides", "transformGizmo", "origin"};
static_assert(viewportNames.size() == static_cast<std::size_t>(Scene::ViewportHelper::Count));

Scene::ViewportFlags intersectViewport(Scene::ViewportFlags a, Scene::ViewportFlags b)
{
    return {a.visible && b.visible, a.pickable && b.pickable, a.helpers && b.helpers};
}

Core::Uuid viewportId(const std::string& text)
{
    auto id = Core::Uuid::parse(text);
    if (!id || !id->isValid() || id->toString() != text)
        throw std::runtime_error("Invalid viewport preference UUID");
    return *id;
}

Scene::ViewportFlags readViewportFlags(const nlohmann::json& value)
{
    if (!value.is_array() || value.size() != 3)
        throw std::runtime_error("Invalid viewport flags");
    return {value.at(0).get<bool>(), value.at(1).get<bool>(), value.at(2).get<bool>()};
}
}

ViewportPreferences::ViewportPreferences(const std::filesystem::path& settings, bool legacyIcons)
{
    if (settings.empty() || !std::filesystem::is_directory(settings))
        throw std::invalid_argument("Missing project settings directory");
    path_ = std::filesystem::absolute(settings) / "EditorViewport.json";
    using H = Scene::ViewportHelper;
    if (!std::filesystem::exists(path_)) {
        setEnabled(H::Origin,false);
        for (auto type : {H::CameraIcon, H::CameraFrustum, H::LightIcon, H::LightRange})
            setEnabled(type, legacyIcons);
        return;
    }
    std::ifstream input(path_, std::ios::binary);
    if (!input) throw std::runtime_error("Cannot open viewport preferences");
    const auto doc = nlohmann::json::parse(input);
    if (doc.at("version") != 1 || !doc.at("scenes").is_object())
        throw std::runtime_error("Invalid viewport preference version or scenes");
    for (std::size_t i=0; i<viewportNames.size(); ++i)
        defaults_.enabled_[i] = i == static_cast<std::size_t>(H::Origin)
            ? doc.at("helpers").value(viewportNames[i], false)
            : doc.at("helpers").at(viewportNames[i]).get<bool>();
    for (const auto& [key, entities] : doc.at("scenes").items()) {
        auto& rules = records_[viewportId(key)];
        if (!entities.is_object()) throw std::runtime_error("Invalid viewport entities");
        for (const auto& [entity, config] : entities.items())
            rules.emplace(viewportId(entity), Rules{readViewportFlags(config.at("self")),
                readViewportFlags(config.at("subtree"))});
    }
}

void ViewportPreferences::setEnabled(Scene::ViewportHelper type, bool enabled)
{
    defaults_.enabled_.at(static_cast<std::size_t>(type)) = enabled;
}

void ViewportPreferences::set(Core::Uuid sceneId, const Scene::Scene& scene,
    std::span<const Scene::Entity> entities, ViewportScope scope, ViewportField field, bool value)
{
    if (!sceneId.isValid() || (scope != ViewportScope::Self && scope != ViewportScope::Subtree))
        throw std::invalid_argument("Invalid scene or viewport scope");
    bool Scene::ViewportFlags::* member;
    switch (field) {
    case ViewportField::Visible: member = &Scene::ViewportFlags::visible; break;
    case ViewportField::Pickable: member = &Scene::ViewportFlags::pickable; break;
    case ViewportField::Helpers: member = &Scene::ViewportFlags::helpers; break;
    default: throw std::invalid_argument("Invalid viewport field");
    }
    for (auto entity : entities)
        if (!scene.isAlive(entity)) throw std::invalid_argument("Stale viewport entity");
    auto& rules = records_[sceneId];
    for (auto entity : entities) {
        auto& rule = rules[entity.id];
        auto& flags = scope == ViewportScope::Self ? rule.self : rule.subtree;
        flags.*member = value;
        if (rule.self == Scene::ViewportFlags{} && rule.subtree == Scene::ViewportFlags{})
            rules.erase(entity.id);
    }
    if (rules.empty()) records_.erase(sceneId);
}

void ViewportPreferences::resetScene(Core::Uuid sceneId)
{
    records_.erase(sceneId);
}

std::shared_ptr<const Scene::ViewportFilter> ViewportPreferences::resolve(
    Core::Uuid sceneId, const Scene::Scene& scene) const
{
    auto result = std::make_shared<Scene::ViewportFilter>(defaults_);
    const auto found = records_.find(sceneId);
    if (found == records_.end()) return result;
    const auto& rules = found->second;
    // Iterative parent walk avoids recursion on deep imported hierarchies.
    auto& states = result->states_;
    std::vector<Scene::Entity> chain;
    for (const auto entity : scene.borrowEntities()) {
        auto current = entity;
        Scene::ViewportFlags inherited;
        while (true) {
            auto [it, inserted] = states.try_emplace(current.id);
            if (!inserted) {
                if (std::ranges::find(chain, current) != chain.end())
                    throw std::logic_error("Cyclic viewport hierarchy");
                inherited = intersectViewport(it->second.inherited, it->second.subtree);
                break;
            }
            chain.push_back(current);
            const auto parent = scene.getComponent<Scene::TransformComponent>(current).parent;
            if (!parent) break;
            current = {*parent};
            if (!scene.isAlive(current)) throw std::logic_error("Missing viewport parent");
        }
        while (!chain.empty()) {
            const auto id = chain.back().id;
            chain.pop_back();
            auto& state = states.at(id);
            if (const auto it = rules.find(id); it != rules.end()) {
                state.self = it->second.self;
                state.subtree = it->second.subtree;
            }
            state.inherited = inherited;
            inherited = intersectViewport(inherited, state.subtree);
            state.effective = intersectViewport(inherited, state.self);
            if (!state.effective.visible) state.effective = {false, false, false};
        }
    }
    return result;
}

bool ViewportPreferences::save(std::string* error) const
{
    nlohmann::json doc{{"version",1},{"scenes",nlohmann::json::object()}};
    for (std::size_t i=0; i<viewportNames.size(); ++i)
        doc["helpers"][viewportNames[i]] = defaults_.enabled_[i];
    const auto flags = [](Scene::ViewportFlags f) {
        return nlohmann::json::array({f.visible, f.pickable, f.helpers});
    };
    for (const auto& [id,rules] : records_)
        for (const auto& [entity,rule] : rules)
            doc["scenes"][id.toString()][entity.toString()] =
                {{"self",flags(rule.self)}, {"subtree",flags(rule.subtree)}};
    return Core::writeTextFileAtomic(path_, doc.dump(2), error);
}
}
