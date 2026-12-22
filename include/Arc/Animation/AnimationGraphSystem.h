#pragma once

#include <Arc/Animation/AnimationGraph.h>
#include <Arc/Physics/PhysicsTypes.h>
#include <Arc/Scene/Scene.h>

#include <map>

namespace Arc::Animation
{
class AnimatorSystem;

struct GraphEntityEvent
{
    Scene::Entity entity;
    Event event;
    std::uint64_t binding, playbackRevision;
};

using CharacterAnimationSource = std::function<std::optional<Physics::CharacterState>(Scene::Entity)>;

// Host-owned, single-threaded runtime. The scene must outlive the system.
class AnimationGraphSystem
{
public:
    explicit AnimationGraphSystem(Scene::Scene& scene, AnimatorSystem* legacy = nullptr)
        : scene_(scene), legacy_(legacy) {}
    ~AnimationGraphSystem();
    AnimationGraphSystem(const AnimationGraphSystem&) = delete;
    AnimationGraphSystem& operator=(const AnimationGraphSystem&) = delete;

    bool bindSprite(Scene::Entity, AnimationGraph, std::shared_ptr<const Flipbook>, std::string& error);
    bool bindSkeleton(Scene::Entity, AnimationGraph, std::shared_ptr<const Assets::ModelAsset>,
        Core::Uuid skeleton, std::optional<std::uint32_t> motionNode, std::string& error);
    bool unbind(Scene::Entity);
    void clear();
    [[nodiscard]] const AnimationGraphPlayer* player(Scene::Entity) const;
    [[nodiscard]] bool ownsSprite(Scene::Entity) const;
    void setAttachmentModels(std::map<Core::Uuid, std::shared_ptr<const Assets::ModelAsset>> models);
    bool setBoolean(Scene::Entity, std::string_view, bool);
    bool setNumber(Scene::Entity, std::string_view, double);
    bool trigger(Scene::Entity, std::string_view);
    bool resetTrigger(Scene::Entity, std::string_view);
    bool play(Scene::Entity, Core::Uuid state, bool restart = false);
    bool seek(Scene::Entity, double);
    bool setSpeed(Scene::Entity, double);
    bool setPaused(Scene::Entity, bool);
    [[nodiscard]] std::vector<GraphEntityEvent> advance(double seconds, const CharacterAnimationSource& = {}, double timeScale = 1);
    [[nodiscard]] bool current(const GraphEntityEvent&) const;
    [[nodiscard]] std::span<const SkinPoseOverride> skinPoses() const { return skinPoses_; }
    [[nodiscard]] const std::string& lastError() const { return error_; }
    [[nodiscard]] std::uint64_t droppedEvents() const { return dropped_; }

private:
    struct Instance
    {
        AnimationGraphPlayer playback;
        std::shared_ptr<const Assets::ModelAsset> model;
        Core::Uuid skeleton, baseTexture;
        glm::vec4 baseUv{0, 0, 1, 1};
        std::uint64_t binding = 0;
    };

    bool compatible(Scene::Entity, const Instance&) const;
    void prune();
    Instance* instance(Scene::Entity);
    void restore(Scene::Entity, const Instance&);
    void applySprite(Scene::Entity, const Instance&);
    void refresh(Scene::Entity, const Instance&);
    void prepareSkinPoses();

    Scene::Scene& scene_;
    AnimatorSystem* legacy_;
    std::map<Core::Uuid, Instance> instances_;
    std::map<Core::Uuid, std::shared_ptr<const Assets::ModelAsset>> attachmentModels_;
    std::vector<SkinPoseOverride> skinPoses_;
    std::uint64_t lastBinding_ = 0, dropped_ = 0;
    std::string error_;
};
}
