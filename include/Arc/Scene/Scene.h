#pragma once
#include <Arc/Scene/ViewportFilter.h>

#include <Arc/Core/Uuid.h>
#include <Arc/Scene/Components.h>
#include <Arc/Scene/SceneSettings.h>
#include <Arc/Scene/SparseComponentStorage.h>
#include <tuple>
#include <Arc/Scene/InstancePool.h>

#include <glm/mat4x4.hpp>

#include <cstddef>
#include <memory>
#include <iterator>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Arc::Scene
{
struct Entity final
{
    Core::Uuid id;
    auto operator<=>(const Entity&) const = default;
};

// Viewport extent is physical pixels; input/output points use logical pixels.
struct ViewportMetrics { float width=0, height=0, pixelRatio=1; };
struct CameraMatrices { glm::mat4 view{1}, projection{1}; bool homogeneousDepth=false; };
struct WorldRay { glm::vec3 origin{0}, direction{0,0,-1}; };
[[nodiscard]] CameraMatrices cameraMatrices(const CameraComponent& camera, const glm::mat4& world,
    ViewportMetrics viewport, bool homogeneousDepth);
[[nodiscard]] std::optional<glm::vec3> worldToScreen(const CameraMatrices& camera, ViewportMetrics viewport, glm::vec3 world);
[[nodiscard]] std::optional<WorldRay> screenToWorldRay(const CameraMatrices& camera, ViewportMetrics viewport, glm::vec2 logicalPoint);

class Scene final
{
    template<class C> static constexpr bool denseComponent = !std::is_same_v<C, AnimationGraphComponent>;
public:
    enum class WorldTransformUpdate { Full, ReuseUnchanged };
    enum class AttachmentRule { KeepLocal, KeepWorld };

    // Explicit synchronization snapshot, not a promise that live components stay fresh.
    // No refresh, membership change or Scene replacement until the view is released.
    // Direct component writes are allowed; they appear in live queries or the next sync.
    class WorldTransformView final
    {
    public:
        WorldTransformView(const WorldTransformView&) = delete;
        WorldTransformView& operator=(const WorldTransformView&) = delete;
        WorldTransformView(WorldTransformView&& other) noexcept;
        WorldTransformView& operator=(WorldTransformView&&) = delete;
        ~WorldTransformView();
        [[nodiscard]] const glm::mat4& matrix(Entity entity) const;
        [[nodiscard]] std::size_t entityCount() const;
        [[nodiscard]] std::size_t computedMatrixCount() const;
        [[nodiscard]] std::uint64_t refreshSerial() const;
    private:
        friend class Scene;
        explicit WorldTransformView(const Scene& scene) noexcept;
        const Scene* scene_;
    };
    // Move-only borrow: the Scene must outlive it. Iterators/references must not escape
    // the guard. Component writes are allowed; entity membership and Scene replacement
    // are rejected while any guard is alive (also in Release). Not a thread lock.
    class EntityView final
    {
    public:
        EntityView(const EntityView&) = delete;
        EntityView& operator=(const EntityView&) = delete;
        EntityView(EntityView&& other) noexcept;
        EntityView& operator=(EntityView&&) = delete;
        ~EntityView();
        [[nodiscard]] auto begin() const noexcept { return view().begin(); }
        [[nodiscard]] auto end() const noexcept { return view().end(); }
        [[nodiscard]] std::size_t size() const noexcept { return view().size(); }
        [[nodiscard]] bool empty() const noexcept { return view().empty(); }
        [[nodiscard]] const Entity& operator[](std::size_t index) const { return view()[index]; }
        [[nodiscard]] const Entity& front() const { return view().front(); }
        [[nodiscard]] const Entity& back() const { return view().back(); }
    private:
        friend class Scene;
        explicit EntityView(const Scene& scene);
        [[nodiscard]] std::span<const Entity> view() const noexcept;
        const Scene* scene_;
    };

    // Append during bulk creation, sort once when the last batch finishes. This is
    // an ordering scope, not a transaction: unwinding retains successful mutations.
    // Snapshots remain available; borrowEntities() is rejected until all batches end.
    class EntityBatch final
    {
    public:
        EntityBatch(const EntityBatch&) = delete;
        EntityBatch& operator=(const EntityBatch&) = delete;
        EntityBatch(EntityBatch&& other) noexcept;
        EntityBatch& operator=(EntityBatch&&) = delete;
        ~EntityBatch();
        void finish() noexcept;
    private:
        friend class Scene;
        EntityBatch(Scene& scene, std::size_t additionalEntities);
        Scene* scene_;
    };

    explicit Scene(std::string name = "Untitled");
    Scene(const Scene& other);
    Scene& operator=(const Scene& other);
    Scene(Scene&& other);
    Scene& operator=(Scene&& other);
    ~Scene();

    [[nodiscard]] Entity createEntity(std::string name = "Entity");
    [[nodiscard]] Entity createEntityWithId(Core::Uuid id, std::string name = "Entity");
    [[nodiscard]] bool destroyEntity(Entity entity);
    [[nodiscard]] bool isAlive(Entity entity) const noexcept;
    [[nodiscard]] std::size_t entityCount() const noexcept;
    [[nodiscard]] std::vector<Entity> entities() const;
    // Owned UUID-ordered snapshot of entities currently owning ScriptComponent.
    [[nodiscard]] std::vector<Entity> scriptEntities() const;
    [[nodiscard]] EntityView borrowEntities() const;
    // Iterate matching live entities. A dense component supplies the smallest
    // candidate set where available. Iteration order is unspecified.
    template<class... Components> class ComponentQuery final
    {
    public:
        ComponentQuery(const ComponentQuery&) = delete;
        ComponentQuery& operator=(const ComponentQuery&) = delete;
        ComponentQuery(ComponentQuery&& other) noexcept
            : scene_(std::exchange(other.scene_, nullptr)), entities_(std::move(other.entities_)), ids_(other.ids_) {}
        ~ComponentQuery() { if (scene_) --scene_->activeComponentQueries_; }

        class Iterator
        {
        public:
            Entity operator*() const { return query_->candidate(index_); }
            Iterator& operator++() { ++index_; filter(); return *this; }
            bool operator==(std::default_sentinel_t) const { return index_ == query_->count(); }
        private:
            friend class ComponentQuery;
            explicit Iterator(const ComponentQuery& query) : query_(&query) { filter(); }
            void filter()
            {
                while (index_ < query_->count()
                    && !(query_->scene_->template hasComponent<Components>(query_->candidate(index_)) && ...))
                    ++index_;
            }
            const ComponentQuery* query_;
            std::size_t index_ = 0;
        };
        Iterator begin() const { return Iterator(*this); }
        std::default_sentinel_t end() const noexcept { return {}; }
    private:
        friend class Scene;
        explicit ComponentQuery(const Scene& scene) : scene_(&scene)
        {
            if constexpr ((denseComponent<Components> || ...)) {
                const auto choose = [&]<class C> {
                    if constexpr (denseComponent<C>) {
                        const auto ids = scene.template denseStorage<C>().ids();
                        if (!ids_ || ids.size() < ids_->size()) ids_ = ids;
                    }
                };
                (choose.template operator()<Components>(), ...);
            } else entities_.emplace(scene.borrowEntities());
            ++scene_->activeComponentQueries_;
        }
        std::size_t count() const { return ids_ ? ids_->size() : entities_->size(); }
        Entity candidate(std::size_t index) const { return ids_ ? Entity{(*ids_)[index]} : (*entities_)[index]; }
        const Scene* scene_;
        std::optional<EntityView> entities_;
        std::optional<std::span<const Core::Uuid>> ids_;
    };
    template<class... Components> [[nodiscard]] ComponentQuery<Components...> query() const
    {
        static_assert(sizeof...(Components) > 0);
        return ComponentQuery<Components...>(*this);
    }
    [[nodiscard]] EntityBatch batchEntityChanges(std::size_t additionalEntities = 0);

    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    void setName(std::string name);
    [[nodiscard]] const SceneSettings& settings() const noexcept { return settings_; }
    [[nodiscard]] bool setSettings(const SceneSettings& value) noexcept
    {
        if (!validSceneSettings(value)) return false;
        settings_ = value;
        return true;
    }
    [[nodiscard]] const EnvironmentSettings& environmentSettings() const noexcept { return settings_.environment; }
    [[nodiscard]] bool setEnvironmentSettings(const EnvironmentSettings& value) noexcept
    {
        if (!validEnvironmentSettings(value)) return false;
        settings_.environment = value;
        return true;
    }
    [[nodiscard]] const PhysicsSettings& physicsSettings() const noexcept { return settings_.physics; }
    [[nodiscard]] bool setPhysicsSettings(PhysicsSettings value) noexcept
    {
        if (!validPhysicsSettings(value)) return false;
        settings_.physics = value;
        return true;
    }
    [[nodiscard]] std::string_view entityName(Entity entity) const;
    void setEntityName(Entity entity, std::string name);

    [[nodiscard]] bool setParent(Entity child, std::optional<Entity> parent,
        AttachmentRule rule = AttachmentRule::KeepLocal, std::string* error = nullptr);
    [[nodiscard]] bool setTransform(Entity entity, TransformComponent transform, std::string* error = nullptr);
    [[nodiscard]] TransformComponent worldTransformComponents(Entity entity) const;
    [[nodiscard]] bool setWorldTransform(Entity entity, TransformComponent world, std::string* error = nullptr);
    [[nodiscard]] glm::mat4 localTransform(Entity entity) const;
    // Transient local matrices for animated visual attachments. Authored TRS is
    // still stored in TransformComponent and used for scene/prefab serialization.
    void setBoneAttachmentTransforms(std::map<Core::Uuid, glm::mat4> transforms);
    [[nodiscard]] glm::mat4 worldTransform(Entity entity) const;
    [[nodiscard]] WorldTransformView synchronizeWorldTransforms(
        WorldTransformUpdate update = WorldTransformUpdate::Full) const;

    template<typename Component, typename... Arguments>
    Component& addComponent(Entity entity, Arguments&&... arguments);

    template<typename Component>
    [[nodiscard]] bool hasComponent(Entity entity) const;

    // References can move when this component pool changes. Retain Entity IDs across structural edits.
    template<typename Component>
    decltype(auto) getComponent(Entity entity);

    template<typename Component>
    decltype(auto) getComponent(Entity entity) const;

    template<typename Component>
    bool removeComponent(Entity entity);

    InstancePool& addInstancePool(Entity owner, Core::Uuid resource);
    [[nodiscard]] InstancePool* findInstancePool(Entity owner);
    [[nodiscard]] const InstancePool* findInstancePool(Entity owner) const;

private:
    std::map<Core::Uuid, glm::mat4> boneAttachmentTransforms_;
    std::unordered_map<Core::Uuid, InstancePool> instancePools_;
    struct EntityData { std::string name; };

    EntityData& requireEntity(Entity entity)
    {
        const auto found = entities_.find(entity.id);
        if (found == entities_.end())
            throw std::out_of_range("Entity is not alive in this scene");
        return found->second;
    }
    const EntityData& requireEntity(Entity entity) const
    {
        const auto found = entities_.find(entity.id);
        if (found == entities_.end())
            throw std::out_of_range("Entity is not alive in this scene");
        return found->second;
    }
    bool isDescendantOf(Entity candidate, Entity ancestor) const;
    void requireStructuralMutationAllowed() const;
    void requireReplacementAllowed() const;
    void requireComponentMutationAllowed() const;
    void ensureEntityIndex() const;
    void ensureEntityOrder() const noexcept;
    void invalidateWorldTransformIndex() noexcept;

    struct WorldTransformCache;

    std::string name_;
    SceneSettings settings_;
    std::tuple<
        Detail::SparseComponentStorage<TransformComponent>,
        Detail::SparseComponentStorage<SpriteComponent>,
        Detail::SparseComponentStorage<AnimatorComponent>,
        Detail::SparseComponentStorage<CameraComponent>,
        Detail::SparseComponentStorage<ScriptComponent>,
        Detail::SparseComponentStorage<RigidBody2DComponent>,
        Detail::SparseComponentStorage<BoxCollider2DComponent>,
        Detail::SparseComponentStorage<MeshRendererComponent>,
        Detail::SparseComponentStorage<SkeletonComponent>,
        Detail::SparseComponentStorage<BoneAttachmentComponent>,
        Detail::SparseComponentStorage<LightComponent>,
        Detail::SparseComponentStorage<RigidBody3DComponent>,
        Detail::SparseComponentStorage<Collider3DComponent>,
        Detail::SparseComponentStorage<CharacterControllerComponent>> componentPools_;

    template<class C> auto& denseStorage()
    { return std::get<Detail::SparseComponentStorage<C>>(componentPools_); }
    template<class C> const auto& denseStorage() const
    { return std::get<Detail::SparseComponentStorage<C>>(componentPools_); }
    std::unordered_map<Core::Uuid, EntityData> entities_;
    mutable std::vector<Entity> orderedEntities_;
    mutable std::vector<Entity> orderedScriptEntities_;
    mutable bool scriptIndexValid_ = false;
    // Copied scenes start without derived data. Rebuild from this Scene's IDs only.
    mutable bool entityIndexValid_ = true;
    mutable bool entityOrderDirty_ = false;
    mutable std::size_t entitySortedPrefix_ = 0;
    mutable std::size_t activeEntityBorrows_ = 0;
    mutable std::size_t activeComponentQueries_ = 0;
    std::size_t entityBatchDepth_ = 0;
    mutable std::unique_ptr<WorldTransformCache> worldTransforms_;
    mutable std::size_t activeWorldTransformViews_ = 0;
};

// Ordered once before batching. Texture grouping may only combine adjacent entries.
[[nodiscard]] std::vector<Entity> spriteDrawOrder(const Scene& scene, const Scene::WorldTransformView& transforms,
    const glm::mat4& view);
[[nodiscard]] glm::mat4 spriteModel(const SpriteComponent& sprite, const glm::mat4& world, const glm::mat4& view);
[[nodiscard]] std::optional<Entity> raycastSprites(const Scene& scene, const CameraMatrices& camera,
    ViewportMetrics viewport, glm::vec2 point, const ViewportFilter* filter = nullptr);

template<typename Component, typename... Arguments>
Component& Scene::addComponent(Entity entity, Arguments&&... arguments)
{
    requireComponentMutationAllowed();
    static_cast<void>(requireEntity(entity));
    auto& value = denseStorage<Component>().emplace(entity.id, std::forward<Arguments>(arguments)...);
    if constexpr (std::is_same_v<Component, ScriptComponent>) scriptIndexValid_ = false;
    return value;
}

template<typename Component>
bool Scene::hasComponent(const Entity entity) const
{
    if constexpr (std::is_same_v<Component, AnimationGraphComponent>) {
        const auto* animator = denseStorage<AnimatorComponent>().find(entity.id);
        return animator && animator->legacyGraphView;
    } else return denseStorage<Component>().contains(entity.id);
}

template<typename Component>
decltype(auto) Scene::getComponent(const Entity entity)
{
    if constexpr (std::is_same_v<Component, AnimationGraphComponent>)
        return std::as_const(*this).getComponent<Component>(entity);
    else {
        auto* value = denseStorage<Component>().find(entity.id);
        if (!value) {
            static_cast<void>(requireEntity(entity));
            throw std::logic_error("Entity does not own this component");
        }
        return *value;
    }
}

template<typename Component>
decltype(auto) Scene::getComponent(const Entity entity) const
{
    if constexpr (std::is_same_v<Component, AnimationGraphComponent>) {
        const auto& animator = getComponent<AnimatorComponent>(entity);
        return AnimationGraphComponent{animator.animationAsset, animator.initialGraphState,
            animator.boolOverrides, animator.numberOverrides};
    } else {
        const auto* value = denseStorage<Component>().find(entity.id);
        if (!value) {
            static_cast<void>(requireEntity(entity));
            throw std::logic_error("Entity does not own this component");
        }
        return *value;
    }
}

template<typename Component>
bool Scene::removeComponent(const Entity entity)
{
    requireComponentMutationAllowed();
    static_cast<void>(requireEntity(entity));
    if constexpr (std::is_same_v<Component, TransformComponent>) return false;
    else {
        const bool removed = denseStorage<Component>().erase(entity.id);
        if constexpr (std::is_same_v<Component, ScriptComponent>) {
            if (removed) scriptIndexValid_ = false;
        }
        return removed;
    }
}
}
