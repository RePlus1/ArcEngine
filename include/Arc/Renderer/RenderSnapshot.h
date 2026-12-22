#pragma once

#include <Arc/Animation/Skeleton.h>
#include <Arc/Core/ParallelJobs.h>
#include <Arc/Renderer/LightingFrame.h>
#include <Arc/Physics/PhysicsTypes.h>
#include <Arc/Runtime/GameUi.h>
#include <Arc/Scene/Scene.h>
#include <array>
#include <memory>
#include <mutex>

namespace Arc::Rendering
{
// Backend-neutral values. Capture on the Scene owner thread and consume after
// releasing its world-matrix borrow. No native handles or borrowed Scene data.
struct RenderSnapshot final
{
    struct Camera { Core::Uuid entity; Scene::CameraComponent settings; glm::mat4 world{1}; };
    struct Sprite { Core::Uuid entity; Scene::SpriteComponent settings; glm::mat4 world{1}; };
    struct Mesh { Core::Uuid entity; Scene::MeshRendererComponent settings; glm::mat4 world{1}; };
    struct Selection { glm::mat4 world{1}; std::optional<glm::vec2> spriteSize; };

    std::optional<Camera> camera;
    LightingFrame lighting;
    std::vector<Sprite> sprites;
    std::vector<Mesh> meshes;
    std::map<Core::Uuid, Scene::SkeletonComponent> skeletons;
    std::optional<Selection> selection;
    std::vector<Animation::SkinPoseOverride> skinPoses;
    std::vector<Physics::DebugLine> physicsLines;
    std::vector<Runtime::UiQuad> ui;

    void clear()
    {
        camera.reset();
        lighting={};
        selection.reset();
        sprites.clear();
        meshes.clear();
        skeletons.clear();
        skinPoses.clear();
        physicsLines.clear();
        ui.clear();
    }

    void capture(const Scene::Scene& scene, Core::Uuid selected = {},
        std::span<const Animation::SkinPoseOverride> poses = {},
        std::span<const Physics::DebugLine> lines = {}, std::span<const Runtime::UiQuad> quads = {},
        bool requirePrimaryCamera = false, const Scene::ViewportFilter* filter = nullptr)
    {
        std::string lightingError;
        const auto capturedLighting=captureLighting(scene,lightingError,filter);
        if(!capturedLighting)throw std::logic_error(lightingError);
        lighting=*capturedLighting;
        camera.reset();
        selection.reset();
        sprites.clear();
        skeletons.clear();
        skinPoses.assign(poses.begin(), poses.end());
        physicsLines.assign(lines.begin(), lines.end());
        if (filter) std::erase_if(physicsLines,[&](const Physics::DebugLine& line) {
            return line.colliderOwner.isValid() && (!scene.isAlive({line.colliderOwner}) ||
                !filter->show(line.colliderOwner,Scene::ViewportHelper::Collider));
        });
        ui.assign(quads.begin(), quads.end());
        for (const auto entity : scene.query<Scene::CameraComponent>()) {
            const auto& settings = scene.getComponent<Scene::CameraComponent>(entity);
            if (settings.primary && (!camera || entity.id < camera->entity))
                camera = Camera{entity.id, settings};
        }
        if (requirePrimaryCamera && !camera) {
            meshes.clear();
            return;
        }
        auto transforms = scene.synchronizeWorldTransforms(Scene::Scene::WorldTransformUpdate::ReuseUnchanged);
        if (camera) camera->world = transforms.matrix({camera->entity});
        for (const auto entity : scene.query<Scene::SpriteComponent>()) {
            if (filter && !filter->visible(entity.id)) continue;
            sprites.push_back({entity.id, scene.getComponent<Scene::SpriteComponent>(entity), transforms.matrix(entity)});
        }
        std::size_t meshCount = 0;
        for (const auto entity : scene.query<Scene::MeshRendererComponent>()) {
            if (filter && !filter->visible(entity.id)) continue;
            const auto& mesh = scene.getComponent<Scene::MeshRendererComponent>(entity);
            if (!Scene::validMeshRenderer(mesh)) throw std::logic_error("Invalid mesh binding");
            if (!mesh.enabled) continue;
            if (meshCount == meshes.size()) meshes.emplace_back();
            auto& entry = meshes[meshCount++];
            entry.entity = entity.id;
            entry.settings = mesh;
            entry.world = transforms.matrix(entity);
            const Scene::Entity owner{mesh.skeletonOwner};
            if (!skeletons.contains(owner.id) && scene.hasComponent<Scene::SkeletonComponent>(owner))
                skeletons.emplace(owner.id, scene.getComponent<Scene::SkeletonComponent>(owner));
        }
        meshes.resize(meshCount);
        // Stable mesh order preserves transparent and equal-depth draw ties.
        std::ranges::sort(meshes, {}, &Mesh::entity);
        if (scene.isAlive({selected}) && (!filter || filter->state(selected).effective.helpers)) {
            selection = Selection{transforms.matrix({selected}), {}};
            if (scene.hasComponent<Scene::SpriteComponent>({selected}))
                selection->spriteSize = scene.getComponent<Scene::SpriteComponent>({selected}).size;
        }
    }
};

struct PreparedSprite final
{
    std::size_t source = 0;
    glm::mat4 model{1};
    float depth = 0;
    int group = 0;
    bool visible = true;
};

inline bool spriteInFrustum(const glm::mat4& clip, bool homogeneousDepth)
{
    std::array<bool, 6> outside{true, true, true, true, true, true};
    for (float x : {-0.5F, 0.5F}) {
        for (float y : {-0.5F, 0.5F}) {
            const auto p = clip * glm::vec4(x, y, 0, 1);
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || !std::isfinite(p.w))
                return true;
            const std::array distances{p.x + p.w, p.w - p.x, p.y + p.w,
                p.w - p.y, p.z + (homogeneousDepth ? p.w : 0.0F), p.w - p.z};
            for (std::size_t i = 0; i < outside.size(); ++i)
                outside[i] = outside[i] && distances[i] < -1e-5F * std::max(1.0F, std::abs(p.w));
        }
    }
    return std::ranges::none_of(outside, [](bool value) { return value; });
}

inline void prepareSprites(const RenderSnapshot& snapshot, const glm::mat4& view,
    const glm::mat4& viewProjection, bool homogeneousDepth, std::vector<PreparedSprite>& result)
{
    result.resize(snapshot.sprites.size());
    Core::ParallelJobs::shared().run(result.size(), 128, [&](std::size_t i) {
        const auto& sprite = snapshot.sprites[i];
        if (!Scene::validSprite(sprite.settings)) throw std::logic_error("Invalid Sprite drawing policy");
        const int group = sprite.settings.depthMode == 0 ? 2 : (sprite.settings.alphaMode == 2 ? 1 : 0);
        const auto model = Scene::spriteModel(sprite.settings, sprite.world, view);
        result[i] = {i, model, (view * sprite.world[3]).z, group,
            spriteInFrustum(viewProjection * model, homogeneousDepth)};
    });
    std::erase_if(result, [](const PreparedSprite& sprite) { return !sprite.visible; });
    std::ranges::sort(result, [&](const PreparedSprite& a, const PreparedSprite& b) {
        if (a.group != b.group) return a.group < b.group;
        if (a.group == 1 && a.depth != b.depth) return a.depth < b.depth;
        const auto& first = snapshot.sprites[a.source];
        const auto& second = snapshot.sprites[b.source];
        if (a.group == 2 && first.settings.layer != second.settings.layer)
            return first.settings.layer < second.settings.layer;
        return first.entity < second.entity;
    });
}

class RenderSnapshotBuffer final
{
    enum class Status { Free, Writing, Ready, Reading };
    struct Slot { RenderSnapshot frame; Status status = Status::Free; std::uint64_t sequence = 0; };
    struct State
    {
        std::mutex mutex;
        std::array<Slot, 2> slots;
        std::uint64_t sequence = 0, epoch = 0;
        bool closed = false;
    };

public:
    class Writer
    {
    public:
        Writer(Writer&&) noexcept = default;
        Writer(const Writer&) = delete;
        ~Writer()
        {
            if (state_) {
                const std::lock_guard lock(state_->mutex);
                auto& slot = state_->slots[index_];
                slot.frame.clear();
                slot.status = Status::Free;
            }
        }
        RenderSnapshot& frame() { return state_->slots[index_].frame; }
        bool publish()
        {
            auto state = std::move(state_);
            if (!state) return false;
            const std::lock_guard lock(state->mutex);
            auto& slot = state->slots[index_];
            if (state->closed || state->epoch != epoch_) {
                slot.frame.clear();
                slot.status = Status::Free;
                return false;
            }
            slot.sequence = ++state->sequence;
            slot.status = Status::Ready;
            return true;
        }
    private:
        friend class RenderSnapshotBuffer;
        Writer(std::shared_ptr<State> state, std::size_t index)
            : state_(std::move(state)), index_(index), epoch_(state_->epoch) {}
        std::shared_ptr<State> state_;
        std::size_t index_;
        std::uint64_t epoch_;
    };

    class Reader
    {
    public:
        Reader(Reader&&) noexcept = default;
        Reader(const Reader&) = delete;
        ~Reader()
        {
            if (state_) {
                const std::lock_guard lock(state_->mutex);
                auto& slot = state_->slots[index_];
                if (state_->epoch != epoch_) slot.frame.clear();
                slot.status = Status::Free;
            }
        }
        const RenderSnapshot& frame() const { return state_->slots[index_].frame; }
    private:
        friend class RenderSnapshotBuffer;
        Reader(std::shared_ptr<State> state, std::size_t index)
            : state_(std::move(state)), index_(index), epoch_(state_->epoch) {}
        std::shared_ptr<State> state_;
        std::size_t index_;
        std::uint64_t epoch_;
    };

    RenderSnapshotBuffer() = default;
    RenderSnapshotBuffer(const RenderSnapshotBuffer&) = delete;
    RenderSnapshotBuffer& operator=(const RenderSnapshotBuffer&) = delete;
    ~RenderSnapshotBuffer() { close(); }

    [[nodiscard]] std::optional<Writer> tryWrite()
    {
        const std::lock_guard lock(state_->mutex);
        if (state_->closed) return {};
        std::optional<std::size_t> candidate;
        for (std::size_t i = 0; i < state_->slots.size(); ++i) {
            const auto& slot = state_->slots[i];
            if (slot.status == Status::Free) { candidate = i; break; }
            if (slot.status == Status::Ready
                && (!candidate || slot.sequence < state_->slots[*candidate].sequence)) candidate = i;
        }
        // Drop the oldest unconsumed frame if possible. A borrowed frame is never overwritten.
        if (!candidate) return {};
        state_->slots[*candidate].status = Status::Writing;
        return Writer(state_, *candidate);
    }

    [[nodiscard]] std::optional<Reader> tryReadLatest()
    {
        const std::lock_guard lock(state_->mutex);
        if (state_->closed) return {};
        std::optional<std::size_t> latest;
        for (std::size_t i = 0; i < state_->slots.size(); ++i) {
            const auto& slot = state_->slots[i];
            if (slot.status == Status::Ready
                && (!latest || slot.sequence > state_->slots[*latest].sequence)) latest = i;
        }
        if (!latest) return {};
        for (auto& slot : state_->slots)
            if (slot.status == Status::Ready) slot.status = Status::Free;
        state_->slots[*latest].status = Status::Reading;
        return Reader(state_, *latest);
    }

    void invalidate() { reset(false); }
    void close() { reset(true); }

private:
    void reset(bool close)
    {
        const std::lock_guard lock(state_->mutex);
        state_->closed = state_->closed || close;
        ++state_->epoch;
        for (auto& slot : state_->slots) {
            if (slot.status == Status::Writing || slot.status == Status::Reading) continue;
            slot.frame.clear();
            slot.status = Status::Free;
        }
    }
    std::shared_ptr<State> state_ = std::make_shared<State>();
};
}
