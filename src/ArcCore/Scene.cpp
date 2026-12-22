#include <Arc/Scene/Scene.h>

#include <glm/ext/matrix_transform.hpp>
#include <glm/ext/matrix_clip_space.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <new>
#include <limits>
#include <utility>

namespace Arc::Scene
{
namespace {
bool finiteMatrix(const glm::mat4& m) {
    for(int c=0;c<4;++c) for(int r=0;r<4;++r) if(!std::isfinite(m[c][r])) return false;
    return true;
}
bool validViewport(ViewportMetrics v) {
    return std::isfinite(v.width) && std::isfinite(v.height) && std::isfinite(v.pixelRatio)
        && v.width>0 && v.height>0 && v.pixelRatio>0;
}
}
CameraMatrices cameraMatrices(const CameraComponent& camera, const glm::mat4& world,
    ViewportMetrics viewport, bool homogeneousDepth)
{
    if(!validCamera(camera) || !validViewport(viewport) || !finiteMatrix(world)
        || glm::determinant(world)==0) throw std::logic_error("Invalid camera, viewport or singular camera Transform");
    CameraMatrices result;
    result.view=glm::inverse(world); result.homogeneousDepth=homogeneousDepth;
    const float aspect=viewport.width/viewport.height;
    if(camera.projectionMode==1)
        result.projection=homogeneousDepth ? glm::perspectiveRH_NO(camera.verticalFovRadians,aspect,camera.nearPlane,camera.farPlane)
            : glm::perspectiveRH_ZO(camera.verticalFovRadians,aspect,camera.nearPlane,camera.farPlane);
    else {
        const float h=camera.orthographicHeight*0.5F, w=h*aspect;
        result.projection=homogeneousDepth ? glm::orthoRH_NO(-w,w,-h,h,camera.nearPlane,camera.farPlane)
            : glm::orthoRH_ZO(-w,w,-h,h,camera.nearPlane,camera.farPlane);
    }
    if(!finiteMatrix(result.view) || !finiteMatrix(result.projection)) throw std::logic_error("Non-finite camera matrices");
    return result;
}
std::optional<glm::vec3> worldToScreen(const CameraMatrices& camera, ViewportMetrics v, glm::vec3 world)
{
    if(!validViewport(v)) return {};
    const auto clip=camera.projection*camera.view*glm::vec4(world,1);
    if(!std::isfinite(clip.w) || clip.w<=1e-7F) return {};
    const auto p=glm::vec3(clip)/clip.w;
    if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)) return {};
    return glm::vec3((p.x+1)*0.5F*v.width/v.pixelRatio,(1-p.y)*0.5F*v.height/v.pixelRatio,
        camera.homogeneousDepth ? (p.z+1)*0.5F : p.z);
}
std::optional<WorldRay> screenToWorldRay(const CameraMatrices& camera, ViewportMetrics v, glm::vec2 point)
{
    if(!validViewport(v)||!std::isfinite(point.x)||!std::isfinite(point.y)) return {};
    const auto inverse=glm::inverse(camera.projection*camera.view);
    if(!finiteMatrix(inverse)) return {};
    const float x=2*point.x*v.pixelRatio/v.width-1, y=1-2*point.y*v.pixelRatio/v.height;
    auto a=inverse*glm::vec4(x,y,camera.homogeneousDepth ? -1.0F : 0.0F,1);
    auto b=inverse*glm::vec4(x,y,1,1);
    if(std::abs(a.w)<1e-7F||std::abs(b.w)<1e-7F) return {};
    const auto origin=glm::vec3(a)/a.w, delta=glm::vec3(b)/b.w-origin;
    const float length=glm::length(delta);
    if(!std::isfinite(length)||length<1e-7F) return {};
    return WorldRay{origin,delta/length};
}
glm::mat4 spriteModel(const SpriteComponent& sprite, const glm::mat4& world, const glm::mat4& view)
{
    if(!validSprite(sprite)) throw std::logic_error("Invalid spatial Sprite");
    auto model=world;
    if(sprite.billboard) {
        const auto camera=glm::inverse(view);
        if(!finiteMatrix(camera)) throw std::logic_error("Invalid billboard camera");
        auto basis=glm::mat3(camera);
        if(sprite.billboardLock) {
            const auto up=sprite.billboardLock==1?glm::vec3(0,1,0):glm::normalize(sprite.billboardAxis);
            auto right=glm::cross(up,basis[2]);
            // At a pole the camera right vector defines the remaining roll.
            if(glm::length(right)<1.e-5F) right=basis[0]-up*glm::dot(up,basis[0]);
            right=glm::normalize(right);
            basis=glm::mat3(right,up,glm::cross(right,up));
        }
        for(int i=0;i<3;++i) model[i]=glm::vec4(glm::normalize(basis[i])*glm::length(glm::vec3(world[i])),0);
        if(glm::determinant(glm::mat3(world))<0) model[0]=-model[0];
    }
    return glm::scale(model,glm::vec3(sprite.size,1));
}
std::vector<Entity> spriteDrawOrder(const Scene& scene, const Scene::WorldTransformView& transforms, const glm::mat4& view)
{
    struct SortEntry {
        Entity entity;
        int group;
        int layer;
        float depth;
    };
    std::vector<SortEntry> entries;
    for(const auto e:scene.borrowEntities()) if(scene.hasComponent<SpriteComponent>(e)) {
        const auto& sprite=scene.getComponent<SpriteComponent>(e);
        if(!validSprite(sprite)) throw std::logic_error("Invalid Sprite drawing policy");
        const int group=sprite.depthMode==0 ? 2 : (sprite.alphaMode==2 ? 1 : 0);
        // Read component/world keys once per sprite rather than on every comparison.
        const float depth=group==1 ? (view*transforms.matrix(e)[3]).z : 0.0F;
        entries.push_back({e,group,sprite.layer,depth});
    }
    std::ranges::sort(entries,[](const SortEntry& a,const SortEntry& b) {
        if(a.group!=b.group) return a.group<b.group;
        if(a.group==1) {
            if(a.depth!=b.depth) return a.depth<b.depth; // RH view: more negative is farther away.
        }
        if(a.group==2 && a.layer!=b.layer) return a.layer<b.layer;
        return a.entity.id<b.entity.id;
    });
    std::vector<Entity> sprites;
    sprites.reserve(entries.size());
    for(const auto& entry:entries) sprites.push_back(entry.entity);
    return sprites;
}

std::optional<Entity> raycastSprites(const Scene& scene,const CameraMatrices& camera,ViewportMetrics viewport,glm::vec2 point,
    const ViewportFilter* filter)
{
    const auto ray=screenToWorldRay(camera,viewport,point);if(!ray)return {};
    auto transforms=scene.synchronizeWorldTransforms(Scene::WorldTransformUpdate::ReuseUnchanged);
    std::optional<Entity> best;float distance=std::numeric_limits<float>::max();int layer=std::numeric_limits<int>::min();bool overlay=false;
    for(auto e:scene.borrowEntities()) {
        if(filter && !filter->pickable(e.id))continue;
        if(!scene.hasComponent<SpriteComponent>(e))continue;
        const auto& sprite=scene.getComponent<SpriteComponent>(e);
        const auto model=spriteModel(sprite,transforms.matrix(e),camera.view);
        if(glm::determinant(model)==0)continue;
        const auto inverse=glm::inverse(model);
        const auto origin=glm::vec3(inverse*glm::vec4(ray->origin,1));
        const auto direction=glm::vec3(inverse*glm::vec4(ray->direction,0));
        if(std::abs(direction.z)<1e-7F)continue;
        if(sprite.depthMode==1&&!sprite.doubleSided && glm::dot(ray->direction,
            glm::cross(glm::vec3(model[0]),glm::vec3(model[1])))>=0)continue;
        const float t=-origin.z/direction.z;const auto local=origin+t*direction;
        if(t<0 || std::abs(local.x)>0.5F || std::abs(local.y)>0.5F)continue;
        const auto world=glm::vec3(model*glm::vec4(local,1));const auto pixel=worldToScreen(camera,viewport,world);
        if(!pixel || pixel->z<0 || pixel->z>1)continue;
        const bool legacy=sprite.depthMode==0;
        const float d=glm::dot(world-ray->origin,ray->direction);
        if(!best || (legacy&&!overlay) || (legacy==overlay && (legacy ? (sprite.layer>layer || (sprite.layer==layer && e.id>best->id)) : (d<distance || (d==distance&&e.id<best->id))))) {
            best=e;distance=d;overlay=legacy;layer=sprite.layer;
        }
    }
    return best;
}

struct Scene::WorldTransformCache
{
    bool indexValid = false;
    bool valid = false; // Previous completed inputs, never a live-write freshness flag.
    std::unordered_map<Core::Uuid, std::size_t> indices;
    // unordered_map rehash preserves element addresses. Membership changes
    // invalidate this index; Scene copies start cold and moves carry the nodes.
    // Point at the optional slot so remove/re-add is observed, never a dead value.
    std::vector<std::size_t> transformIndices;
    std::vector<TransformComponent> current;
    std::vector<TransformComponent> previous;
    std::vector<glm::mat4> matrices;
    std::vector<std::size_t> parents;
    std::vector<std::uint8_t> states;
    std::vector<std::size_t> stack;
    std::vector<std::size_t> parentFirstOrder;
    std::vector<std::uint64_t> versions;
    std::vector<std::uint64_t> parentVersions;
    std::map<Core::Uuid, glm::mat4> attachmentLocals;
    std::uint64_t nextVersion = 0;
    std::uint64_t serial = 0;
    std::size_t computed = 0;
};

namespace
{
glm::mat4 transformMatrix(const TransformComponent& transform)
{
    if (!validTransform(transform)) throw std::logic_error("Invalid spatial Transform");
    glm::mat4 result=glm::mat4_cast(canonicalRotation(transform.rotation));
    result[0]*=transform.scale.x;result[1]*=transform.scale.y;result[2]*=transform.scale.z;
    result[3]=glm::vec4(transform.translation,1);
    return result;
}

bool sameTransform(const TransformComponent& a, const TransformComponent& b)
{
    return a.translation == b.translation && a.rotation == b.rotation
        && a.scale == b.scale && a.parent == b.parent;
}

bool closeSpatialMatrices(const glm::mat4& a, const glm::mat4& b)
{
    if(!finiteMatrix(a)||!finiteMatrix(b))return false;
    // Rotation roundoff near a zero matrix entry grows with the entire scaled
    // basis column. Compare each column in its own units: a large X scale must
    // never hide shear/error on a small Y or Z scale.
    for(int c=0;c<3;++c) {
        const float magnitude=std::max(glm::length(glm::vec3(a[c])),glm::length(glm::vec3(b[c])));
        for(int r=0;r<3;++r)if(std::abs(a[c][r]-b[c][r])>1e-5F*magnitude)return false;
        if(std::abs(a[c][3]-b[c][3])>1e-5F)return false;
    }
    for(int r=0;r<4;++r)
        if(std::abs(a[3][r]-b[3][r])>1e-5F+1e-5F*std::max(std::abs(a[3][r]),std::abs(b[3][r])))return false;
    return true;
}

TransformComponent decomposeSpatial(const glm::mat4& matrix)
{
    if(!finiteMatrix(matrix)) throw std::logic_error("Non-finite spatial matrix");
    TransformComponent result;
    result.translation=glm::vec3(matrix[3]);
    glm::mat3 basis(matrix);
    for(int i=0;i<3;++i) {
        result.scale[i]=glm::length(basis[i]);
        if(result.scale[i]<=1e-6F) throw std::logic_error("Spatial TRS requires nonzero scale");
        basis[i]/=result.scale[i];
    }
    if(glm::determinant(basis)<0) {basis[0]=-basis[0];result.scale.x=-result.scale.x;}
    result.rotation=canonicalRotation(glm::quat_cast(basis));
    if(!validTransform(result)) throw std::logic_error("Invalid spatial decomposition");
    const auto rebuilt=transformMatrix(result);
    if(!closeSpatialMatrices(rebuilt,matrix))throw std::logic_error("Spatial TRS cannot represent shear");
    return result;
}
}

TransformComponent Scene::worldTransformComponents(Entity entity) const { return decomposeSpatial(worldTransform(entity)); }
bool Scene::setWorldTransform(Entity entity, TransformComponent world, std::string* error)
{
    try {
        if(!validTransform(world)) throw std::logic_error("Invalid world Transform");
        const auto parent=getComponent<TransformComponent>(entity).parent;
        const auto desired=transformMatrix(world);
        const auto parentWorld=parent ? worldTransform(Entity{*parent}) : glm::mat4(1);
        if(glm::determinant(parentWorld)==0) throw std::logic_error("Singular parent Transform");
        auto local=decomposeSpatial(glm::inverse(parentWorld)*desired); local.parent=parent;
        const auto rebuilt=parentWorld*transformMatrix(local);
        if(!closeSpatialMatrices(rebuilt,desired))throw std::logic_error("World Transform inverse is unstable");
        return setTransform(entity,local,error);
    } catch(const std::exception& e) {if(error)*error=e.what();return false;}
}

Scene::Scene(std::string name)
    : name_(std::move(name))
{
    if (name_.empty())
        name_ = "Untitled";
}

Scene::Scene(const Scene& other)
    : instancePools_(other.instancePools_), name_(other.name_), settings_(other.settings_),
      componentPools_(other.componentPools_), entities_(other.entities_), entityIndexValid_(entities_.empty())
{
}

Scene& Scene::operator=(const Scene& other)
{
    if (this == &other) return *this;
    requireReplacementAllowed();
    Scene copy(other);
    name_.swap(copy.name_);
    std::swap(settings_, copy.settings_);
    entities_.swap(copy.entities_);
    instancePools_.swap(copy.instancePools_);
    componentPools_.swap(copy.componentPools_);
    orderedEntities_.swap(copy.orderedEntities_);
    worldTransforms_.swap(copy.worldTransforms_);
    boneAttachmentTransforms_.clear();
    scriptIndexValid_ = false;
    entityIndexValid_ = copy.entityIndexValid_;
    entityOrderDirty_ = false;
    entitySortedPrefix_ = 0;
    return *this;
}

Scene::Scene(Scene&& other) : Scene()
{
    *this = std::move(other);
}

Scene& Scene::operator=(Scene&& other)
{
    if (this == &other) return *this;
    requireReplacementAllowed();
    other.requireReplacementAllowed();
    decltype(componentPools_) previousPools;
    name_ = std::move(other.name_);
    settings_ = other.settings_;
    entities_ = std::move(other.entities_);
    instancePools_ = std::exchange(other.instancePools_, {});
    componentPools_.swap(previousPools);
    componentPools_.swap(other.componentPools_);
    orderedEntities_ = std::move(other.orderedEntities_);
    worldTransforms_ = std::move(other.worldTransforms_);
    boneAttachmentTransforms_ = std::move(other.boneAttachmentTransforms_);
    orderedScriptEntities_ = std::move(other.orderedScriptEntities_);
    scriptIndexValid_ = other.scriptIndexValid_;
    entityIndexValid_ = other.entityIndexValid_;
    entityOrderDirty_ = other.entityOrderDirty_;
    entitySortedPrefix_ = other.entitySortedPrefix_;
    // A moved-from Scene remains a coherent, reusable empty Scene.
    other.entities_.clear();
    other.orderedEntities_.clear();
    other.orderedScriptEntities_.clear();
    other.scriptIndexValid_ = true;
    other.entityIndexValid_ = true;
    other.entityOrderDirty_ = false;
    other.entitySortedPrefix_ = 0;
    return *this;
}

Scene::~Scene()
{
    assert(activeEntityBorrows_ == 0 && activeComponentQueries_ == 0
        && entityBatchDepth_ == 0 && activeWorldTransformViews_ == 0);
}

void Scene::requireStructuralMutationAllowed() const
{
    requireComponentMutationAllowed();
    if (activeEntityBorrows_ != 0 || activeWorldTransformViews_ != 0)
        throw std::logic_error("Cannot change Scene entity membership during borrowed traversal");
}

void Scene::requireComponentMutationAllowed() const
{
    if (activeComponentQueries_ != 0)
        throw std::logic_error("Cannot change component or entity membership during a Scene query");
}

void Scene::requireReplacementAllowed() const
{
    requireStructuralMutationAllowed();
    if (entityBatchDepth_ != 0)
        throw std::logic_error("Cannot replace or move a Scene during an entity batch");
}

void Scene::ensureEntityIndex() const
{
    if (entityIndexValid_) return;
    // Publish only a complete index. A failed allocation leaves the Scene unchanged
    // and retryable, without a half-built cache or a borrow count to unwind.
    // The count constructor can propagate a Debug STL proxy allocation failure;
    // its default constructor is noexcept in MSVC even when that proxy allocates.
    std::vector<Entity> rebuilt(0);
    rebuilt.reserve(entities_.size());
    for (const auto& [id, data] : entities_)
    {
        static_cast<void>(data);
        rebuilt.push_back(Entity{id});
    }
    std::ranges::sort(rebuilt, {}, &Entity::id);
    orderedEntities_.swap(rebuilt);
    entitySortedPrefix_ = orderedEntities_.size();
    entityOrderDirty_ = false;
    entityIndexValid_ = true;
}

void Scene::ensureEntityOrder() const noexcept
{
    assert(entityIndexValid_); // Cold batches defer rebuilding; only a built index is finalized.
    if (entityOrderDirty_)
    {
        const auto middle = orderedEntities_.begin() + entitySortedPrefix_;
        std::sort(middle, orderedEntities_.end());
        try
        {
            // Only the appended suffix is sorted; retain the existing sorted prefix.
            std::inplace_merge(orderedEntities_.begin(), middle, orderedEntities_.end());
        }
        catch (const std::bad_alloc&)
        {
            // Finalizing a scope must not throw if the merge scratch allocation fails.
            std::ranges::sort(orderedEntities_, {}, &Entity::id);
        }
        entityOrderDirty_ = false;
        entitySortedPrefix_ = orderedEntities_.size();
    }
}

Scene::EntityView::EntityView(const Scene& scene) : scene_(&scene)
{
    if (scene.entityBatchDepth_ != 0)
        throw std::logic_error("Cannot borrow Scene entities during an entity batch");
    scene.ensureEntityIndex();
    ++scene.activeEntityBorrows_;
}

Scene::EntityView::EntityView(EntityView&& other) noexcept
    : scene_(std::exchange(other.scene_, nullptr)) {}

Scene::EntityView::~EntityView()
{
    if (scene_) --scene_->activeEntityBorrows_;
}

std::span<const Entity> Scene::EntityView::view() const noexcept
{
    return scene_ ? std::span<const Entity>(scene_->orderedEntities_) : std::span<const Entity>{};
}

Scene::EntityView Scene::borrowEntities() const { return EntityView(*this); }

Scene::EntityBatch::EntityBatch(Scene& scene, std::size_t additionalEntities) : scene_(&scene)
{
    scene.requireStructuralMutationAllowed();
    if (additionalEntities > scene.orderedEntities_.max_size() - scene.entityCount())
        throw std::length_error("Scene entity batch is too large");
    if (additionalEntities)
    {
        if (scene.entityIndexValid_)
            scene.orderedEntities_.reserve(scene.entityCount() + additionalEntities);
        scene.entities_.reserve(scene.entityCount() + additionalEntities);
    }
    if (scene.entityBatchDepth_ == 0 && scene.entityIndexValid_)
        scene.entitySortedPrefix_ = scene.orderedEntities_.size();
    ++scene.entityBatchDepth_;
}

Scene::EntityBatch::EntityBatch(EntityBatch&& other) noexcept
    : scene_(std::exchange(other.scene_, nullptr)) {}
Scene::EntityBatch::~EntityBatch() { finish(); }
void Scene::EntityBatch::finish() noexcept
{
    if (auto* scene = std::exchange(scene_, nullptr))
        if (--scene->entityBatchDepth_ == 0 && scene->entityIndexValid_) scene->ensureEntityOrder();
}

Scene::EntityBatch Scene::batchEntityChanges(std::size_t additionalEntities)
{
    return EntityBatch(*this, additionalEntities);
}

Entity Scene::createEntity(std::string name)
{
    requireStructuralMutationAllowed();
    Core::Uuid id;
    do
    {
        id = Core::Uuid::generate();
    } while (entities_.contains(id));
    return createEntityWithId(id, std::move(name));
}

Entity Scene::createEntityWithId(const Core::Uuid id, std::string name)
{
    requireStructuralMutationAllowed();
    if (!id.isValid())
        throw std::invalid_argument("Entity UUID must be valid");
    if (entities_.contains(id))
        throw std::logic_error("Entity UUID already exists in this scene");
    if (name.empty())
        name = "Entity";

    auto& transforms = denseStorage<TransformComponent>();
    const auto inserted = entities_.emplace(id, EntityData{std::move(name)}).first;
    try
    {
        transforms.emplace(id);
        invalidateWorldTransformIndex();
        if (!entityIndexValid_) return Entity{id}; // No consumer yet: retain the cold cache across writes.
        if (entityBatchDepth_ != 0)
        {
            orderedEntities_.push_back(Entity{id});
            entityOrderDirty_ = entityOrderDirty_ || (orderedEntities_.size() > 1
                && orderedEntities_[orderedEntities_.size() - 2].id > id);
        }
        else
        {
            const auto position = std::ranges::lower_bound(orderedEntities_, id, {}, &Entity::id);
            orderedEntities_.insert(position, Entity{id});
        }
    }
    catch (...)
    {
        transforms.erase(id);
        entities_.erase(inserted);
        throw;
    }
    return Entity{id};
}

bool Scene::destroyEntity(const Entity entity)
{
    if (!isAlive(entity))
        return false;
    requireStructuralMutationAllowed();

    std::vector<Entity> children;
    const auto& transforms = denseStorage<TransformComponent>();
    for (std::size_t i = 0; i < transforms.ids().size(); ++i)
    {
        if (transforms.values()[i].parent == entity.id)
            children.push_back(Entity{transforms.ids()[i]});
    }
    for (const Entity child : children)
        static_cast<void>(destroyEntity(child));

    // Script row relocation may need to construct an optional before moving it.
    denseStorage<ScriptComponent>().erase(entity.id);
    entities_.erase(entity.id);
    instancePools_.erase(entity.id);
    std::apply([&](auto&... pools) { (pools.erase(entity.id), ...); }, componentPools_);
    boneAttachmentTransforms_.erase(entity.id);
    scriptIndexValid_ = false;
    invalidateWorldTransformIndex();
    if (entityIndexValid_)
    {
        const auto position = entityOrderDirty_ ? std::ranges::find(orderedEntities_, entity)
            : std::ranges::lower_bound(orderedEntities_, entity.id, {}, &Entity::id);
        if (static_cast<std::size_t>(position - orderedEntities_.begin()) < entitySortedPrefix_)
            --entitySortedPrefix_;
        orderedEntities_.erase(position);
    }
    return true;
}

bool Scene::isAlive(const Entity entity) const noexcept
{
    return entity.id.isValid() && entities_.contains(entity.id);
}

std::size_t Scene::entityCount() const noexcept
{
    return entities_.size();
}

std::vector<Entity> Scene::entities() const
{
    ensureEntityIndex();
    ensureEntityOrder();
    return orderedEntities_;
}

std::vector<Entity> Scene::scriptEntities() const
{
    if (!scriptIndexValid_)
    {
        // Count construction lets Debug STL proxy allocation failures propagate.
        std::vector<Entity> rebuilt(0);
        const auto ids = denseStorage<ScriptComponent>().ids();
        rebuilt.reserve(ids.size());
        for (const auto id : ids) rebuilt.push_back(Entity{id});
        std::ranges::sort(rebuilt, {}, &Entity::id);
        orderedScriptEntities_.swap(rebuilt);
        scriptIndexValid_ = true;
    }
    return orderedScriptEntities_;
}

void Scene::setName(std::string name)
{
    name_ = name.empty() ? "Untitled" : std::move(name);
}

std::string_view Scene::entityName(const Entity entity) const
{
    return requireEntity(entity).name;
}

void Scene::setEntityName(const Entity entity, std::string name)
{
    requireEntity(entity).name = name.empty() ? "Entity" : std::move(name);
}

bool Scene::setTransform(const Entity entity, TransformComponent transform, std::string* error)
{
    const auto fail = [&](const char* message) { if (error) *error = message; return false; };
    if (!isAlive(entity) || !validTransform(transform)) return fail("Invalid entity or non-finite/zero quaternion Transform");
    if (transform.parent)
    {
        const Entity parent{*transform.parent};
        if (!isAlive(parent) || parent == entity) return fail("Invalid parent or self attachment");
        // Validate the entire ancestor path, including malformed direct writes.
        auto cursor = parent;
        for (std::size_t depth = 0;; ++depth)
        {
            if (cursor == entity || depth >= entityCount()) return fail("Cyclic parent hierarchy");
            const auto& t = getComponent<TransformComponent>(cursor);
            if (!validTransform(t)) return fail("Invalid ancestor Transform");
            if (!t.parent) break;
            cursor = Entity{*t.parent};
            if (!isAlive(cursor)) return fail("Missing ancestor");
        }
    }
    transform.rotation = canonicalRotation(transform.rotation);
    getComponent<TransformComponent>(entity) = transform;
    if (error) error->clear();
    return true;
}

bool Scene::setParent(const Entity child, const std::optional<Entity> parent,
    const AttachmentRule rule, std::string* error)
{
    const auto fail = [&](const char* message) { if (error) *error = message; return false; };
    if (!isAlive(child) || (parent && !isAlive(*parent))) return fail("Invalid attachment entity");
    auto candidate = getComponent<TransformComponent>(child);
    candidate.parent = parent ? std::optional<Core::Uuid>(parent->id) : std::nullopt;
    if (rule == AttachmentRule::KeepWorld)
    {
        try
        {
            const glm::mat4 oldWorld = worldTransform(child);
            const glm::mat4 parentWorld = parent ? worldTransform(*parent) : glm::mat4(1);
            for (int axis = 0; axis < 3; ++axis)
                if (glm::length(glm::vec3(parentWorld[axis])) <= 1e-6F) return fail("KeepWorld requires invertible parent scale");
            if (!std::isfinite(glm::determinant(parentWorld)) || glm::determinant(parentWorld) == 0)
                return fail("KeepWorld parent is singular");
            const glm::mat4 local = glm::inverse(parentWorld) * oldWorld;
            glm::mat3 basis(local);
            for (int axis = 0; axis < 3; ++axis)
            {
                candidate.scale[axis] = glm::length(basis[axis]);
                if (!std::isfinite(candidate.scale[axis]) || candidate.scale[axis] <= 1e-6F)
                    return fail("KeepWorld cannot decompose zero scale");
                basis[axis] /= candidate.scale[axis];
            }
            if (glm::determinant(basis) < 0) { basis[0] = -basis[0]; candidate.scale.x = -candidate.scale.x; }
            candidate.rotation = canonicalRotation(glm::quat_cast(basis));
            candidate.translation = glm::vec3(local[3]);
            if (!validTransform(candidate)) return fail("KeepWorld decomposition is not finite");
            const auto rebuilt = transformMatrix(candidate);
            const auto rebuiltWorld = parentWorld * rebuilt;
            if(!closeSpatialMatrices(local,rebuilt))return fail("KeepWorld requires TRS without shear");
            if(!closeSpatialMatrices(oldWorld,rebuiltWorld))return fail("KeepWorld inverse is numerically unstable");
        }
        catch (const std::exception& exception) { if (error) *error = exception.what(); return false; }
    }
    return setTransform(child, candidate, error);
}

glm::mat4 Scene::localTransform(const Entity entity) const
{
    const auto attachment = boneAttachmentTransforms_.find(entity.id);
    if (attachment != boneAttachmentTransforms_.end()) return attachment->second;
    return transformMatrix(getComponent<TransformComponent>(entity));
}

InstancePool& Scene::addInstancePool(Entity owner, Core::Uuid resource)
{
    requireComponentMutationAllowed();
    static_cast<void>(requireEntity(owner));
    const auto [found, inserted] = instancePools_.try_emplace(owner.id, resource);
    if (!inserted) throw std::logic_error("Entity already owns an instance pool");
    return found->second;
}

InstancePool* Scene::findInstancePool(Entity owner)
{
    const auto found = instancePools_.find(owner.id);
    return found == instancePools_.end() ? nullptr : &found->second;
}

const InstancePool* Scene::findInstancePool(Entity owner) const
{
    const auto found = instancePools_.find(owner.id);
    return found == instancePools_.end() ? nullptr : &found->second;
}

void Scene::setBoneAttachmentTransforms(std::map<Core::Uuid, glm::mat4> transforms)
{
    boneAttachmentTransforms_ = std::move(transforms);
}

glm::mat4 Scene::worldTransform(const Entity entity) const
{
    const auto& first = getComponent<TransformComponent>(entity);
    if (!first.parent) return localTransform(entity);
    // Preserve root-to-leaf multiplication order without recursion. Ordinary shallow
    // queries stay on the stack; only unusually deep live queries need heap storage.
    std::array<Entity, 64> shallow;
    std::vector<Entity> deep;
    std::size_t depth = 0;
    Entity cursor = entity;
    for (;;)
    {
        if (depth >= entityCount())
            throw std::logic_error("Cyclic Scene hierarchy at " + cursor.id.toString());
        if (depth < shallow.size()) shallow[depth] = cursor;
        else deep.push_back(cursor);
        ++depth;
        const auto parent = getComponent<TransformComponent>(cursor).parent;
        if (!parent) break;
        cursor = Entity{*parent};
    }
    glm::mat4 result(1.0F);
    bool root = true;
    while (depth)
    {
        --depth;
        const Entity current = depth < shallow.size() ? shallow[depth] : deep[depth - shallow.size()];
        const auto local = localTransform(current);
        result = root ? local : result * local;
        root = false;
    }
    return result;
}

void Scene::invalidateWorldTransformIndex() noexcept
{
    if (worldTransforms_)
    {
        worldTransforms_->indexValid = false;
        worldTransforms_->valid = false;
    }
}

Scene::WorldTransformView Scene::synchronizeWorldTransforms(WorldTransformUpdate update) const
{
    if (entityBatchDepth_ || activeWorldTransformViews_)
        throw std::logic_error("Cannot synchronize world matrices during a batch or active matrix snapshot");
    ensureEntityIndex();
    if (!worldTransforms_) worldTransforms_ = std::make_unique<WorldTransformCache>();
    auto& cache = *worldTransforms_;
    const bool reuseParents = cache.valid && cache.indexValid;
    const bool reuse = update == WorldTransformUpdate::ReuseUnchanged && reuseParents;
    cache.valid = false;
    cache.computed = 0;
    const std::size_t count = orderedEntities_.size();
    const auto& transforms = denseStorage<TransformComponent>();
    if (!cache.indexValid)
    {
        cache.indices.clear();
        cache.indices.reserve(count);
        cache.transformIndices.resize(count);
        for (std::size_t i = 0; i < count; ++i)
        {
            cache.indices.emplace(orderedEntities_[i].id, i);
            cache.transformIndices[i] = transforms.index(orderedEntities_[i].id);
        }
        cache.current.resize(count);
        cache.previous.resize(count);
        cache.matrices.resize(count);
        cache.parents.resize(count);
        cache.states.resize(count);
        cache.stack.reserve(count);
        cache.parentFirstOrder.reserve(count);
        cache.versions.assign(count, 0);
        cache.parentVersions.assign(count, 0);
        cache.indexValid = true;
    }
    bool sameHierarchy = reuseParents;
    // Always read current values and parents, including retained writable references.
    // No bool can detect those direct writes; reuse is decided from captured values.
    const auto values = transforms.values();
    for (std::size_t i = 0; i < count; ++i)
    {
        cache.current[i] = values[cache.transformIndices[i]];
        const auto parent = cache.current[i].parent;
        if (!reuseParents || parent != cache.previous[i].parent) sameHierarchy = false;
        // Membership and UUID-to-index correspondence are unchanged. Comparing the
        // captured parent value detects direct writes without a write-tracking flag.
        if (!parent) cache.parents[i] = count;
        else if (!reuseParents || parent != cache.previous[i].parent)
        {
            const auto found = cache.indices.find(*parent);
            if (found == cache.indices.end())
                throw std::logic_error("Missing Scene parent " + parent->toString() + " for " + orderedEntities_[i].id.toString());
            cache.parents[i] = found->second;
        }
    }
    const auto evaluate = [&](std::size_t i) {
        const auto parent = cache.parents[i];
        const auto parentVersion = parent == count ? 0 : cache.versions[parent];
        const auto id = orderedEntities_[i].id;
        const auto next = boneAttachmentTransforms_.find(id);
        const auto previous = cache.attachmentLocals.find(id);
        const bool hadAttachment = previous != cache.attachmentLocals.end();
        const bool hasAttachment = next != boneAttachmentTransforms_.end();
        const bool changedAttachment = hadAttachment != hasAttachment
            || (hasAttachment && hadAttachment && next->second != previous->second);
        if (!reuse || !sameTransform(cache.current[i], cache.previous[i])
            || parentVersion != cache.parentVersions[i] || changedAttachment)
        {
            const auto local = hasAttachment ? next->second : transformMatrix(cache.current[i]);
            cache.matrices[i] = parent == count ? local : cache.matrices[parent] * local;
            cache.versions[i] = ++cache.nextVersion;
            ++cache.computed;
            cache.previous[i] = cache.current[i];
            cache.parentVersions[i] = parentVersion;
        }
        // Reuse still compares every current field and ancestor version. When equal,
        // rewriting the larger XYZ/quaternion snapshot only adds memory traffic.
    };
    if (sameHierarchy)
    {
        // Every current parent UUID was compared above. The previous successful
        // parent-first order remains valid even if local component values changed.
        for (auto i : cache.parentFirstOrder) evaluate(i);
    }
    else
    {
        std::fill(cache.states.begin(), cache.states.end(), 0);
        cache.stack.clear();
        cache.parentFirstOrder.clear();
        // Rebuild with iterative DFS when membership/parents change or after failure.
        for (std::size_t start = 0; start < count; ++start)
        {
            std::size_t cursor = start;
            while (cursor != count && cache.states[cursor] != 2)
            {
                if (cache.states[cursor] == 1)
                    throw std::logic_error("Cyclic Scene hierarchy at " + orderedEntities_[cursor].id.toString());
                cache.states[cursor] = 1;
                cache.stack.push_back(cursor);
                cursor = cache.parents[cursor];
            }
            while (!cache.stack.empty())
            {
                const auto i = cache.stack.back();
                cache.stack.pop_back();
                evaluate(i);
                cache.states[i] = 2;
                cache.parentFirstOrder.push_back(i);
            }
        }
    }
    cache.valid = true;
    ++cache.serial;
    cache.attachmentLocals = boneAttachmentTransforms_;
    return WorldTransformView(*this);
}

Scene::WorldTransformView::WorldTransformView(const Scene& scene) noexcept : scene_(&scene)
{ ++scene.activeWorldTransformViews_; }
Scene::WorldTransformView::WorldTransformView(WorldTransformView&& other) noexcept
    : scene_(std::exchange(other.scene_, nullptr)) {}
Scene::WorldTransformView::~WorldTransformView()
{ if (scene_) --scene_->activeWorldTransformViews_; }
const glm::mat4& Scene::WorldTransformView::matrix(Entity entity) const
{
    if (!scene_) throw std::logic_error("World matrix snapshot was moved from");
    const auto& cache = *scene_->worldTransforms_;
    const auto found = cache.indices.find(entity.id);
    if (found == cache.indices.end()) throw std::out_of_range("Entity is not in the world matrix snapshot");
    return cache.matrices[found->second];
}
std::size_t Scene::WorldTransformView::entityCount() const
{ return scene_ ? scene_->worldTransforms_->matrices.size() : 0; }
std::size_t Scene::WorldTransformView::computedMatrixCount() const
{ return scene_ ? scene_->worldTransforms_->computed : 0; }
std::uint64_t Scene::WorldTransformView::refreshSerial() const
{ return scene_ ? scene_->worldTransforms_->serial : 0; }

bool Scene::isDescendantOf(Entity candidate, const Entity ancestor) const
{
    std::size_t visited = 0;
    while (isAlive(candidate))
    {
        if (++visited > entityCount()) return true; // Reject linking into an already cyclic hierarchy.
        const auto& transform = getComponent<TransformComponent>(candidate);
        if (!transform.parent.has_value())
            return false;
        if (*transform.parent == ancestor.id)
            return true;
        candidate = Entity{*transform.parent};
    }
    return false;
}
}

#include "ComponentRegistry.inl"

#include "AnimatorSystem.inl"
#include "AnimationGraph.inl"
#include "AnimationGraphSystem.inl"
#include "TransformSpace.inl"
