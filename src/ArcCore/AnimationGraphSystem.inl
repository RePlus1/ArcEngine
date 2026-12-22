#include <Arc/Animation/AnimationGraphSystem.h>
#include <Arc/Animation/AnimatorSystem.h>
#include <Arc/Animation/CharacterSkinning.h>
#include <Arc/Animation/BoneAttachment.h>
#include <Arc/Scene/TransformSpace.h>
#include <Arc/Core/ParallelJobs.h>

namespace Arc::Animation
{
AnimationGraphSystem::~AnimationGraphSystem() { clear(); }

bool AnimationGraphSystem::bindSprite(Scene::Entity entity, AnimationGraph graph,
    std::shared_ptr<const Flipbook> flipbook, std::string& error)
{
    Instance next;
    if (!compatible(entity, next)) {
        error = "Sprite is missing or the standalone graph host does not own its legacy Animator";
        return false;
    }
    if (!instances_.contains(entity.id) && instances_.size() >= 10000) {
        error = "Animation graph instance limit exceeded";
        return false;
    }
    if (!next.playback.bind(std::move(graph), std::move(flipbook), error)) return false;
    unbind(entity);
    if (legacy_) legacy_->release(entity);
    const auto& sprite = scene_.getComponent<Scene::SpriteComponent>(entity);
    next.baseTexture = sprite.textureAsset;
    next.baseUv = sprite.uvRect;
    next.binding = ++lastBinding_;
    const auto result = instances_.emplace(entity.id, std::move(next));
    applySprite(entity, result.first->second);
    return true;
}

bool AnimationGraphSystem::bindSkeleton(Scene::Entity entity, AnimationGraph graph,
    std::shared_ptr<const Assets::ModelAsset> model, Core::Uuid skeleton,
    std::optional<std::uint32_t> motionNode, std::string& error)
{
    Instance next;
    next.model = std::move(model);
    next.skeleton = skeleton;
    if (!next.model || !compatible(entity, next)) {
        error = "Skeletal graph requires a compatible Skeleton component";
        return false;
    }
    if (!instances_.contains(entity.id) && instances_.size() >= 10000) {
        error = "Animation graph instance limit exceeded";
        return false;
    }
    if (!next.playback.bind(std::move(graph), next.model, skeleton, motionNode, error)
        || !next.playback.pose(error))
        return false;
    unbind(entity);
    next.binding = ++lastBinding_;
    instances_.emplace(entity.id, std::move(next));
    prepareSkinPoses();
    return true;
}

bool AnimationGraphSystem::compatible(Scene::Entity entity, const Instance& instance) const
{
    if (!instance.model)
        return scene_.hasComponent<Scene::SpriteComponent>(entity)
            && (legacy_ || !scene_.hasComponent<Scene::AnimatorComponent>(entity));
    if (!scene_.hasComponent<Scene::SkeletonComponent>(entity)) return false;
    const auto& component = scene_.getComponent<Scene::SkeletonComponent>(entity);
    return component.modelAsset == instance.model->id
        && std::ranges::find(component.skeletonAssets, instance.skeleton) != component.skeletonAssets.end();
}

void AnimationGraphSystem::restore(Scene::Entity entity, const Instance& instance)
{
    if (instance.model || !scene_.hasComponent<Scene::SpriteComponent>(entity)) return;
    auto& sprite = scene_.getComponent<Scene::SpriteComponent>(entity);
    const auto sample = instance.playback.sprite();
    // If gameplay replaced the sprite in the meantime, that value wins.
    if (sprite.textureAsset == sample.texture) sprite.textureAsset = instance.baseTexture;
    if (sprite.uvRect == sample.uvRect) sprite.uvRect = instance.baseUv;
}

void AnimationGraphSystem::applySprite(Scene::Entity entity, const Instance& instance)
{
    auto& sprite = scene_.getComponent<Scene::SpriteComponent>(entity);
    const auto sample = instance.playback.sprite();
    sprite.textureAsset = sample.texture;
    sprite.uvRect = sample.uvRect;
}

bool AnimationGraphSystem::unbind(Scene::Entity entity)
{
    const auto found = instances_.find(entity.id);
    if (found == instances_.end()) return false;
    restore(entity, found->second);
    instances_.erase(found);
    std::erase_if(skinPoses_, [&](const SkinPoseOverride& pose) { return pose.owner == entity.id; });
    if (instances_.empty() && attachmentModels_.empty()) scene_.setBoneAttachmentTransforms({});
    return true;
}

void AnimationGraphSystem::prune()
{
    for (auto it = instances_.begin(); it != instances_.end();) {
        const Scene::Entity entity{it->first};
        if (compatible(entity, it->second)) { ++it; continue; }
        restore(entity, it->second);
        std::erase_if(skinPoses_, [&](const SkinPoseOverride& pose) { return pose.owner == entity.id; });
        it = instances_.erase(it);
    }
}

void AnimationGraphSystem::clear()
{
    for (const auto& [id, instance] : instances_) restore({id}, instance);
    instances_.clear();
    attachmentModels_.clear();
    scene_.setBoneAttachmentTransforms({});
    skinPoses_.clear();
    error_.clear();
    dropped_ = 0;
}

const AnimationGraphPlayer* AnimationGraphSystem::player(Scene::Entity entity) const
{
    const auto found = instances_.find(entity.id);
    return found != instances_.end() && compatible(entity, found->second) ? &found->second.playback : nullptr;
}

bool AnimationGraphSystem::ownsSprite(Scene::Entity entity) const
{
    const auto found = instances_.find(entity.id);
    return found != instances_.end() && !found->second.model && compatible(entity, found->second);
}

AnimationGraphSystem::Instance* AnimationGraphSystem::instance(Scene::Entity entity)
{
    const auto found = instances_.find(entity.id);
    return found != instances_.end() && compatible(entity, found->second) ? &found->second : nullptr;
}

bool AnimationGraphSystem::setBoolean(Scene::Entity entity, std::string_view parameter, bool value)
{ auto* current = instance(entity); return current && current->playback.setBoolean(parameter, value); }

bool AnimationGraphSystem::setNumber(Scene::Entity entity, std::string_view parameter, double value)
{ auto* current = instance(entity); return current && current->playback.setNumber(parameter, value); }

bool AnimationGraphSystem::trigger(Scene::Entity entity, std::string_view parameter)
{ auto* current = instance(entity); return current && current->playback.trigger(parameter); }

bool AnimationGraphSystem::resetTrigger(Scene::Entity entity, std::string_view parameter)
{ auto* current = instance(entity); return current && current->playback.resetTrigger(parameter); }

bool AnimationGraphSystem::setSpeed(Scene::Entity entity, double value)
{ auto* current = instance(entity); return current && current->playback.setSpeed(value); }

bool AnimationGraphSystem::setPaused(Scene::Entity entity, bool paused)
{
    auto* current = instance(entity);
    if (!current) return false;
    current->playback.setPaused(paused);
    return true;
}

bool AnimationGraphSystem::play(Scene::Entity entity, Core::Uuid state, bool restart)
{
    auto* current = instance(entity);
    if (!current || !current->playback.play(state, restart)) return false;
    refresh(entity, *current);
    return true;
}

bool AnimationGraphSystem::seek(Scene::Entity entity, double seconds)
{
    auto* current = instance(entity);
    if (!current || !current->playback.seek(seconds)) return false;
    refresh(entity, *current);
    return true;
}

void AnimationGraphSystem::refresh(Scene::Entity entity, const Instance& instance)
{
    error_.clear();
    if (instance.model) prepareSkinPoses();
    else applySprite(entity, instance);
}

void AnimationGraphSystem::prepareSkinPoses()
{
    skinPoses_.clear();
    struct PreparedCharacter
    {
        EvaluatedSkinPose pose;
        std::map<Core::Uuid, std::shared_ptr<const PreparedSkinPalette>> palettes;
    };
    std::map<Core::Uuid, PreparedCharacter> prepared;
    struct PoseJob
    {
        Core::Uuid id;
        AnimationGraphPlayer::PoseSample input;
        std::optional<EvaluatedSkinPose> output;
        std::string error;
    };
    std::vector<PoseJob> jobs;
    for (const auto& [id, instance] : instances_) {
        if (!instance.model || !compatible({id}, instance)) continue;
        if (auto sample = instance.playback.capturePose())
            jobs.push_back({id, std::move(*sample), {}, {}});
        else error_ = "Skeletal graph is not bound";
    }
    Core::ParallelJobs::shared().run(jobs.size(), 2, [&](std::size_t index) {
        auto& job = jobs[index];
        if (const auto pose = job.input.sample(job.error))
            job.output = EvaluatedSkinPose::build(job.input.skeleton(), *pose, job.error);
    });
    for (auto& job : jobs) {
        if (job.output) prepared.emplace(job.id, PreparedCharacter{std::move(*job.output), {}});
        else error_ = std::move(job.error);
    }
    if (prepared.empty() && attachmentModels_.empty()) {
        scene_.setBoneAttachmentTransforms({});
        return;
    }
    std::set<Core::Uuid> physicsBranches;
    for (const auto entity : scene_.borrowEntities()) {
        if (!scene_.hasComponent<Scene::RigidBody2DComponent>(entity)
            && !scene_.hasComponent<Scene::RigidBody3DComponent>(entity)
            && !scene_.hasComponent<Scene::BoxCollider2DComponent>(entity)
            && !scene_.hasComponent<Scene::Collider3DComponent>(entity)
            && !scene_.hasComponent<Scene::CharacterControllerComponent>(entity)) continue;
        auto cursor = entity;
        while (scene_.isAlive(cursor) && physicsBranches.emplace(cursor.id).second) {
            const auto parent = scene_.getComponent<Scene::TransformComponent>(cursor).parent;
            if (!parent) break;
            cursor = {*parent};
        }
    }
    std::map<Core::Uuid, glm::mat4> sockets;
    std::map<std::pair<Core::Uuid, Core::Uuid>, std::optional<EvaluatedSkinPose>> rests;
    for (const auto entity : scene_.borrowEntities()) {
        if (scene_.hasComponent<Scene::BoneAttachmentComponent>(entity)) {
            const auto& attachment = scene_.getComponent<Scene::BoneAttachmentComponent>(entity);
            const auto& offset = scene_.getComponent<Scene::TransformComponent>(entity);
            if (attachment.skeletonAsset.isValid()) {
                const Scene::Entity owner{offset.parent.value_or(Core::Uuid{})};
                const auto active = instances_.find(owner.id);
                const auto savedModel = attachmentModels_.find(owner.id);
                const auto model = active != instances_.end() && active->second.model ? active->second.model
                    : savedModel != attachmentModels_.end() ? savedModel->second : nullptr;
                bool resolved = false;
                if (model && !physicsBranches.contains(entity.id) && scene_.hasComponent<Scene::SkeletonComponent>(owner)) {
                    const auto& component = scene_.getComponent<Scene::SkeletonComponent>(owner);
                    const auto skeleton = std::ranges::find(model->skeletons, attachment.skeletonAsset, &Skeleton::id);
                    if (component.modelAsset == model->id && skeleton != model->skeletons.end()
                        && std::ranges::find(component.skeletonAssets, skeleton->id) != component.skeletonAssets.end()) {
                        const auto node = resolveBoneAttachment(*skeleton, attachment);
                        const EvaluatedSkinPose* pose = nullptr;
                        if (const auto character = prepared.find(owner.id); character != prepared.end()
                            && active->second.skeleton == skeleton->id) pose = &character->second.pose;
                        else {
                            auto [rest, inserted] = rests.try_emplace({owner.id, skeleton->id});
                            if (inserted) {
                                std::string error;
                                rest->second = EvaluatedSkinPose::build(*skeleton, referencePose(*skeleton), error);
                            }
                            if (rest->second) pose = &*rest->second;
                        }
                        if (node && pose) {
                            const auto local = pose->modelTransforms()[*node] * Scene::localTransformMatrix(offset);
                            if (invertibleAffine(local)) { sockets.emplace(entity.id, local); resolved = true; }
                        }
                    }
                }
                if (!resolved) error_ = "Bone attachment has a missing or ambiguous joint, an incompatible parent, or a physics-driven branch";
            }
        }
        if (!scene_.hasComponent<Scene::MeshRendererComponent>(entity)) continue;
        const auto& mesh = scene_.getComponent<Scene::MeshRendererComponent>(entity);
        if (!mesh.enabled) continue;
        const auto character = prepared.find(mesh.skeletonOwner);
        if (character == prepared.end()) continue;
        const auto& instance = instances_.at(mesh.skeletonOwner);
        auto [palette, inserted] = character->second.palettes.try_emplace(mesh.meshAsset);
        if (inserted) {
            const auto& model = *instance.model;
            const auto binding = std::ranges::find(model.skinnedMeshes, mesh.meshAsset, &SkinnedMesh::id);
            if (binding != model.skinnedMeshes.end() && binding->skeleton == instance.skeleton) {
                std::string error;
                palette->second = PreparedSkinPalette::build(character->second.pose, *binding, error);
                if (!palette->second) error_ = std::move(error);
            }
        }
        if (palette->second) skinPoses_.push_back({entity.id, {}, palette->second, mesh.skeletonOwner});
    }
    scene_.setBoneAttachmentTransforms(std::move(sockets));
}

void AnimationGraphSystem::setAttachmentModels(std::map<Core::Uuid, std::shared_ptr<const Assets::ModelAsset>> models)
{
    attachmentModels_ = std::move(models);
}

std::vector<GraphEntityEvent> AnimationGraphSystem::advance(double seconds,
    const CharacterAnimationSource& character, double timeScale)
{
    std::vector<GraphEntityEvent> events;
    if (!inRange(seconds, 0, 3600) || !inRange(timeScale, 0, 100)) return events;
    error_.clear();
    prune();
    for (auto& [id, instance] : instances_) {
        const Scene::Entity entity{id};
        if (character) {
            if (const auto state = character(entity)) {
                auto& playback = instance.playback;
                static_cast<void>(playback.setNumber("speed", std::hypot(double(state->velocity.x), double(state->velocity.z))));
                static_cast<void>(playback.setBoolean("grounded", state->ground == Physics::CharacterGroundState::Grounded));
                static_cast<void>(playback.setNumber("movementMode", state->mode));
            }
        }
        const auto previouslyDropped = instance.playback.droppedEvents();
        static_cast<void>(instance.playback.advance(seconds, timeScale));
        const auto skipped = instance.playback.droppedEvents() - previouslyDropped;
        dropped_ += std::min(skipped, std::numeric_limits<std::uint64_t>::max() - dropped_);
        if (!instance.model) applySprite(entity, instance);
        for (const auto& event : instance.playback.events()) {
            if (events.size() < 4096)
                events.push_back({entity, event, instance.binding, instance.playback.eventRevision()});
            else if (dropped_ < std::numeric_limits<std::uint64_t>::max()) ++dropped_;
        }
    }
    prepareSkinPoses();
    return events;
}

bool AnimationGraphSystem::current(const GraphEntityEvent& event) const
{
    const auto found = instances_.find(event.entity.id);
    return found != instances_.end() && found->second.binding == event.binding
        && found->second.playback.eventRevision() == event.playbackRevision
        && compatible(event.entity, found->second);
}
}
