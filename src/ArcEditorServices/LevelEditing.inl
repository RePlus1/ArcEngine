#include <Arc/Editor/LevelEditing.h>
#include <Arc/Editor/Reflection.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Physics/ScenePhysics.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <map>
#include <set>
#include <random>

namespace Arc::Editor
{
namespace
{
bool levelFail(std::string& error, const char* message) { error = message; return false; }
bool finite3(glm::vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
std::vector<Scene::Entity> subtreeSet(const Scene::Scene& scene, const std::vector<Scene::Entity>& roots)
{
    std::set<Core::Uuid> ids;
    for (auto root : roots) ids.insert(root.id);
    bool changed = true;
    while (changed) {
        changed = false;
        for (auto e : scene.borrowEntities()) {
            const auto p = scene.getComponent<Scene::TransformComponent>(e).parent;
            if (p && ids.contains(*p)) changed |= ids.insert(e.id).second;
        }
    }
    std::vector<Scene::Entity> result;
    for (auto e : scene.borrowEntities()) if (ids.contains(e.id)) result.push_back(e);
    return result;
}
bool copyLevelEntity(const Scene::Scene& from, Scene::Entity source, Scene::Scene& to, Scene::Entity target)
{
    for (const auto& c : ReflectionRegistry::components()) if (c.contains(from, source)) {
        if (!c.contains(to, target) && !c.add(to, target)) return false;
        if (!c.restore(c.write(to, target), c.capture(c.read(from, source)))) return false;
    }
    return true;
}
bool cloneLevelForest(Scene::Scene& target, const Scene::Scene& source, const std::vector<Scene::Entity>& roots,
    glm::vec3 delta, std::vector<Scene::Entity>& created, std::string& error)
{
    const auto entities = subtreeSet(source, roots);
    if (entities.size() > maxBatchEntities) return levelFail(error, "Entity batch exceeds 2048 entities");
    std::map<Core::Uuid, Core::Uuid> ids;
    for (auto e : entities) ids.emplace(e.id, Core::Uuid::generate());
    auto batch = target.batchEntityChanges(entities.size());
    for (auto e : entities) {
        const auto copy = target.createEntityWithId(ids.at(e.id), std::string(source.entityName(e)));
        if (!copyLevelEntity(source, e, target, copy)) return levelFail(error, "Component snapshot could not be copied");
        auto& t = target.getComponent<Scene::TransformComponent>(copy);
        if (t.parent && ids.contains(*t.parent)) t.parent = ids.at(*t.parent);
        if (target.hasComponent<Scene::ScriptComponent>(copy))
            for(auto* script:target.getComponent<Scene::ScriptComponent>(copy).instances()) {
                script->instanceId=Core::Uuid::generate();
            for (auto& [name, value] : script->parameters)
                if (auto* ref = std::get_if<Scene::EntityReference>(&value); ref && ids.contains(ref->id)) ref->id = ids.at(ref->id);
            }
    }
    batch.finish();
    for (auto root : roots) {
        const Scene::Entity copy{ids.at(root.id)};
        auto t = source.getComponent<Scene::TransformComponent>(root);
        const auto parent = t.parent ? source.worldTransform({*t.parent}) : glm::mat4(1);
        if (std::abs(glm::determinant(parent)) < 1e-10F) return levelFail(error, "Cannot duplicate below a singular parent");
        t.translation += glm::vec3(glm::inverse(parent) * glm::vec4(delta, 0));
        if (!target.setTransform(copy, t)) return levelFail(error, "Copied transform is invalid");
        created.push_back(copy);
    }
    return true;
}
class LevelSceneCommand final : public IEditorCommand
{
public:
    LevelSceneCommand(std::string label, Scene::Scene before, Scene::Scene after,
        std::vector<Scene::Entity> selection, std::vector<Scene::Entity> result)
        : label_(std::move(label)), before_(std::move(before)), after_(std::move(after)),
          selection_(std::move(selection)), result_(std::move(result)) {}
    std::string_view label() const noexcept override { return label_; }
    bool execute(EditorServices& s) override { return assign(s, before_, after_, result_); }
    bool undo(EditorServices& s) override { return assign(s, after_, before_, selection_); }
private:
    bool assign(EditorServices& s, const Scene::Scene& expected, const Scene::Scene& next, const std::vector<Scene::Entity>& selection) {
        if (!s.isEditing() || Scene::SceneSerializer::serialize(s.editScene()) != Scene::SceneSerializer::serialize(expected)) return false;
        try { s.editScene() = next; } catch (...) { return false; }
        static_cast<void>(s.selectEntities(selection)); return true;
    }
    std::string label_;
    Scene::Scene before_, after_;
    std::vector<Scene::Entity> selection_, result_;
};
}
std::vector<Scene::Entity> selectionRoots(const Scene::Scene& scene, const std::vector<Scene::Entity>& selected)
{
    std::set<Core::Uuid> ids;
    for (auto e : selected) if (scene.isAlive(e)) ids.insert(e.id);
    std::vector<Scene::Entity> result;
    for (auto e : selected) {
        if (!scene.isAlive(e) || std::find(result.begin(), result.end(), e) != result.end()) continue;
        auto parent = scene.getComponent<Scene::TransformComponent>(e).parent;
        bool covered = false;
        for (std::size_t depth = 0; parent && depth <= scene.entityCount(); ++depth) {
            if (ids.contains(*parent)) { covered = true; break; }
            if (!scene.isAlive({*parent})) break;
            parent = scene.getComponent<Scene::TransformComponent>({*parent}).parent;
        }
        if (!covered) result.push_back(e);
    }
    return result;
}
bool transformSelection(Scene::Scene& scene, const std::vector<Scene::Entity>& selected, const LevelTransform& input, std::string& error)
{
    const auto roots = selectionRoots(scene, selected);
    if (roots.empty() || !finite3(input.translation) || !finite3(input.eulerDegrees) || !finite3(input.scale)
        || !std::isfinite(input.grid) || !std::isfinite(input.angle) || input.grid < 0 || input.angle < 0)
        return levelFail(error, "Select live entities and finite transform values");
    auto move = input.translation, angles = input.eulerDegrees, scale = input.scale;
    for (int axis = 0; axis < 3; ++axis) {
        if (!input.axes[axis]) { move[axis] = angles[axis] = 0; scale[axis] = 1; }
        if (input.grid > 0) move[axis] = std::round(move[axis] / input.grid) * input.grid;
        if (input.angle > 0) angles[axis] = std::round(angles[axis] / input.angle) * input.angle;
        if (std::abs(scale[axis]) < 1e-6F) return levelFail(error, "Zero scale is not invertible");
    }
    const Scene::Scene original = scene;
    glm::vec3 pivot(0);
    for (auto e : roots) pivot += glm::vec3(original.worldTransform(e)[3]);
    pivot /= static_cast<float>(roots.size());
    const auto basis = input.local ? glm::mat4_cast(original.worldTransformComponents(selected.back()).rotation) : glm::mat4(1);
    const auto rotation = glm::mat4_cast(glm::quat(glm::radians(angles)));
    for (auto e : roots) {
        const auto world = original.worldTransform(e);
        const auto center = input.individual ? glm::vec3(world[3]) : pivot;
        const auto change = glm::translate(glm::mat4(1), glm::vec3(basis * glm::vec4(move, 0)))
            * glm::translate(glm::mat4(1), center) * basis * rotation * glm::scale(glm::mat4(1), scale)
            * glm::inverse(basis) * glm::translate(glm::mat4(1), -center);
        const auto desired = change * world;
        Scene::TransformComponent target; target.translation = glm::vec3(desired[3]);
        glm::mat3 axes(desired);
        for(int i=0;i<3;++i) {
            target.scale[i]=glm::length(axes[i]);
            if(target.scale[i]<1e-6F) return levelFail(error,"Transform would introduce singular scale");
            axes[i]/=target.scale[i];
        }
        if(glm::determinant(axes)<0) {axes[0]=-axes[0];target.scale.x=-target.scale.x;}
        target.rotation=glm::normalize(glm::quat_cast(axes));
        const auto rebuilt=glm::translate(glm::mat4(1),target.translation)*glm::mat4_cast(target.rotation)*glm::scale(glm::mat4(1),target.scale);
        for(int c=0;c<4;++c)for(int r=0;r<4;++r) {
            const float magnitude=c<3&&r<3?glm::length(glm::vec3(desired[c])):1+std::abs(desired[c][r]);
            if(!std::isfinite(desired[c][r]) || std::abs(rebuilt[c][r]-desired[c][r])>1e-4F*magnitude)
                return levelFail(error,"Transform would introduce shear or unstable scale");
        }
        if (!scene.setWorldTransform(e, target, &error)) return false;
    }
    error.clear(); return true;
}
bool arrangeSelection(Scene::Scene& scene, const std::vector<Scene::Entity>& selected, int axis, bool distribute, std::string& error)
{
    auto roots = selectionRoots(scene, selected);
    if (axis < 0 || axis > 2 || roots.size() < (distribute ? 3u : 2u)) return levelFail(error, "Alignment needs 2 roots; distribution needs 3");
    std::sort(roots.begin(), roots.end(), [&](auto a, auto b) { return scene.worldTransform(a)[3][axis] < scene.worldTransform(b)[3][axis]; });
    const float low = scene.worldTransform(roots.front())[3][axis], high = scene.worldTransform(roots.back())[3][axis];
    const float anchor = scene.worldTransform(selected.back())[3][axis];
    for (std::size_t i = 0; i < roots.size(); ++i) {
        LevelTransform op; op.translation[axis] = (distribute ? low + (high-low)*static_cast<float>(i)/static_cast<float>(roots.size()-1) : anchor)
            - scene.worldTransform(roots[i])[3][axis];
        if (!transformSelection(scene, {roots[i]}, op, error)) return false;
    }
    return true;
}
bool duplicateSelection(Scene::Scene& scene, const std::vector<Scene::Entity>& selected, std::size_t count, glm::vec3 step,
    std::vector<Scene::Entity>& created, std::string& error)
{
    const auto roots = selectionRoots(scene, selected);
    const auto all = subtreeSet(scene, roots);
    if (roots.empty() || count == 0 || count > maxStrokePlacements || !finite3(step) || all.size()*count > maxBatchEntities)
        return levelFail(error, "Duplicate requires a selection, 1..128 copies and at most 2048 new entities");
    const Scene::Scene source = scene;
    for (std::size_t i = 1; i <= count; ++i)
        if (!cloneLevelForest(scene, source, roots, step*static_cast<float>(i), created, error)) return false;
    return true;
}
std::optional<Scene::Prefab> selectionPrefab(const Scene::Scene& source, const std::vector<Scene::Entity>& selected, std::string& error)
{
    const auto roots = selectionRoots(source, selected);
    if (roots.empty()) { error = "Select entities to save"; return {}; }
    if (roots.size() == 1) return Scene::Prefab::capture(source, roots.front(), error);
    Scene::Scene detached("Collection");
    static_cast<void>(detached.setPhysicsSettings(source.physicsSettings()));
    const auto all = subtreeSet(source, roots);
    if(all.size()+1>1024){error="Collection exceeds 1024 entities";return {};}
    for(auto e:all){const auto copy=detached.createEntityWithId(e.id,std::string(source.entityName(e)));if(!copyLevelEntity(source,e,detached,copy)){error="Cannot copy component";return {};}}
    for(auto e:roots){auto t=source.worldTransformComponents(e);t.parent.reset();if(!detached.setTransform(e,t,&error))return {};}
    const auto root = detached.createEntity("Collection");
    Scene::Prefab prefab{std::move(detached),root,true};
    if(!prefab.validate(error))return {};
    return prefab;
}
std::vector<PrefabPlacement> sampleBrush(const std::vector<glm::vec3>& path, const BrushSettings& settings, std::size_t count, std::string& error)
{
    std::vector<PrefabPlacement> result;
    if (path.empty() || path.size()>2048 || !count || !std::isfinite(settings.spacing) || settings.spacing <= 0
        || settings.plane < 0 || settings.plane > 2 || !std::isfinite(settings.rotationMin) || !std::isfinite(settings.rotationMax)
        || !std::isfinite(settings.scaleMin) || !std::isfinite(settings.scaleMax)
        || settings.rotationMax < settings.rotationMin || settings.scaleMin <= 0 || settings.scaleMax < settings.scaleMin
        || (!settings.weights.empty() && settings.weights.size() != count)) { error = "Invalid brush settings"; return {}; }
    auto weights = settings.weights.empty() ? std::vector<float>(count, 1) : settings.weights;
    float sum = 0; for (float w : weights) { if (!std::isfinite(w) || w < 0) { error = "Invalid palette weights"; return {}; } sum += w; }
    if (!std::isfinite(sum) || sum <= 0) { error = "Palette needs a positive weight"; return {}; }
    std::mt19937 random(settings.seed);
    std::discrete_distribution<std::size_t> pick(weights.begin(), weights.end());
    std::uniform_real_distribution<float> angle(settings.rotationMin, settings.rotationMax), scale(settings.scaleMin, settings.scaleMax);
    const auto add = [&](glm::vec3 point) {
        // Arc-length neighbors are slightly closer in a straight line when the
        // pointer jitters or turns. A full-spacing exclusion deleted those
        // regular samples and created doubled gaps. Reserve the half-spacing
        // neighborhood for retracing/overlap detection instead.
        const float duplicateRadius=settings.spacing*(.5F+1e-4F);
        for (const auto& placed : result) if (glm::distance(placed.position, point) <= duplicateRadius) return;
        PrefabPlacement placed; placed.prefab = pick(random); placed.position = point;
        placed.eulerDegrees[settings.plane == 0 ? 2 : settings.plane == 1 ? 1 : 0] = angle(random);
        placed.scale = glm::vec3(scale(random)); result.push_back(placed);
    };
    for (auto p : path) if (!finite3(p)) { error = "Nonfinite brush path"; return {}; }
    add(path.front()); float remaining = settings.spacing;std::size_t samples=0;
    for (std::size_t i = 1; i < path.size(); ++i) {
        auto start = path[i-1]; const auto end = path[i]; float length = glm::distance(start, end);
        while (length >= remaining && length > 1e-6F) {
            if(++samples>4096){error="Stroke sampling budget exceeded";return {};}
            start += (end-start) * (remaining / length);
            add(start); length = glm::distance(start, end); remaining = settings.spacing;
            if(result.size()>maxStrokePlacements){error="Stroke exceeds 128 placements; split the stroke";return {};}
        }
        remaining -= length;
    }
    error.clear(); return result;
}
bool placePrefabs(Scene::Scene& scene, const std::vector<Scene::Prefab>& prefabs, const std::vector<PrefabPlacement>& placements,
    std::vector<Scene::Entity>& created, std::string& error)
{
    if (placements.empty() || placements.size() > maxStrokePlacements) return levelFail(error, "Stroke requires 1..128 placements");
    std::size_t total = 0;
    for (const auto& p : placements) {
        if (p.prefab >= prefabs.size() || !finite3(p.position) || !finite3(p.eulerDegrees) || !finite3(p.scale)
            || !prefabs[p.prefab].validate(error)) return levelFail(error, "Invalid Prefab or placement");
        total += prefabs[p.prefab].scene.entityCount();
    }
    if (total > maxBatchEntities) return levelFail(error, "Stroke exceeds 2048 new entities");
    for (const auto& p : placements) {
        auto source = prefabs[p.prefab].scene;
        auto& root = source.getComponent<Scene::TransformComponent>(prefabs[p.prefab].root);
        const auto anchor=root.translation;
        root.translation = p.position; root.rotation = glm::normalize(glm::quat(glm::radians(p.eulerDegrees)) * root.rotation); root.scale *= p.scale;
        auto roots=std::vector<Scene::Entity>{prefabs[p.prefab].root};
        if(prefabs[p.prefab].collection) {
            roots.clear();
            for(auto e:source.entities())if(!source.getComponent<Scene::TransformComponent>(e).parent){
                if(e!=prefabs[p.prefab].root){auto t=source.getComponent<Scene::TransformComponent>(e);t.translation=p.position+glm::quat(glm::radians(p.eulerDegrees))*((t.translation-anchor)*p.scale);t.rotation=glm::normalize(glm::quat(glm::radians(p.eulerDegrees))*t.rotation);t.scale*=p.scale;if(!source.setTransform(e,t,&error))return false;}
                roots.push_back(e);
            }
        }
        if (!cloneLevelForest(scene, source, roots, {}, created, error)) return false;
    }
    return true;
}
bool eraseTargets(Scene::Scene& scene, const std::vector<Scene::Entity>& targets, std::string& error)
{
    if (targets.empty() || targets.size() > maxBatchEntities) return levelFail(error, "Select a bounded erase target set");
    for (auto e : targets) if (!scene.isAlive(e)) return levelFail(error, "Erase target no longer exists");
    const auto all = subtreeSet(scene, selectionRoots(scene, targets));
    if(all.size()>maxBatchEntities)return levelFail(error,"Erase exceeds 2048 entities including descendants");
    for (auto e : all) if (scene.isAlive(e)) static_cast<void>(scene.destroyEntity(e));
    return true;
}
bool executeLevelEdit(EditorServices& services, std::string label, LevelMutation edit, std::string& error)
{
    if (!services.isEditing() || services.commandHistory().hasActiveTransaction()) return levelFail(error, "Finish the active operation in Edit mode");
    try {
        auto before = services.editScene(); auto after = before; auto selection = services.selectedEntities();
        if (!edit(after, selection, error)) return false;
        if(services.prefabRoot() && !Scene::Prefab{after,*services.prefabRoot(),services.isPrefabCollection()}.validate(error))return false;
        const auto checked = Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(after));
        if (!checked) { error = checked.message; return false; }
        if(!Physics::ScenePhysics::preflight(after,error,services.physicsMeshProvider()))return false;
        if (!services.executeCommand(std::make_unique<LevelSceneCommand>(std::move(label), std::move(before), std::move(after),
            services.selectedEntities(), std::move(selection)))) return levelFail(error, "Scene changed or is structurally borrowed; batch was not applied");
        error.clear(); return true;
    } catch (const std::exception&) { return levelFail(error, "Batch validation failed; scene was not changed"); }
}
}
