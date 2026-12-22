#pragma once
#include <Arc/Animation/Flipbook.h>
#include <Arc/Scene/Scene.h>
namespace Arc::Animation {
struct EntityEvent { Scene::Entity entity; Event event; std::uint64_t generation=0; };
class AnimatorSystem {
public:
    AnimatorSystem(Scene::Scene&,FlipbookProvider,std::function<bool(Scene::Entity)> graphOwnsSprite = {});
    ~AnimatorSystem();
    AnimatorSystem(const AnimatorSystem&)=delete;
    AnimatorSystem& operator=(const AnimatorSystem&)=delete;
    bool play(Scene::Entity,std::string_view,bool restart=false);
    bool seek(Scene::Entity,double time);
    Sample sample(Scene::Entity);
    bool current(const EntityEvent&)const;
    std::vector<EntityEvent> advance(double dt,double scale=1);
    void clear();
    void release(Scene::Entity);
    const std::string& lastError()const;
    std::size_t instanceCount()const;
    std::uint64_t droppedEvents()const;
private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};
}
