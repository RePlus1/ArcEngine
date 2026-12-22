#include <Arc/Animation/AnimatorSystem.h>
#include <map>
#include <set>
namespace Arc::Animation {
class AnimatorSystem::Impl {
    struct Instance {Core::Uuid resource,baseTexture;glm::vec4 baseUv{0,0,1,1};std::shared_ptr<const Flipbook> asset;FlipbookPlayer player;int initial=0;std::uint64_t generation=0;};
public:
    Impl(Scene::Scene& scene,FlipbookProvider provider,std::function<bool(Scene::Entity)> graphOwnsSprite)
        :scene_(scene),provider_(std::move(provider)),graphOwnsSprite_(std::move(graphOwnsSprite)){}
    bool play(Scene::Entity entity,std::string_view state,bool restart=false) {
        auto* i=sync(entity);if(!i)return false;const auto previous=i->player.sample().state;
        if(!i->player.play(state,restart))return false;
        if(restart||previous!=state)i->generation=++generation_;apply(entity,*i);return true;
    }
    bool seek(Scene::Entity entity,double time) {auto* i=sync(entity);if(!i||!i->player.seek(time))return false;i->generation=++generation_;apply(entity,*i);return true;}
    Sample sample(Scene::Entity entity){auto* i=sync(entity);return i?i->player.sample():Sample{};}
    bool current(const EntityEvent& event)const {const auto found=instances_.find(event.entity.id);return found!=instances_.end()&&found->second.generation==event.generation&&scene_.hasComponent<Scene::AnimatorComponent>(event.entity);}
    std::vector<EntityEvent> advance(double dt,double scale=1) {
        std::vector<EntityEvent> result;std::set<Core::Uuid> live;
        for(auto e:scene_.entities())if(scene_.hasComponent<Scene::AnimatorComponent>(e)&&scene_.hasComponent<Scene::SpriteComponent>(e)) {
            live.insert(e.id);auto* i=sync(e);if(!i)continue;
            const auto& c=scene_.getComponent<Scene::AnimatorComponent>(e);
            i->player.setPaused(c.paused);static_cast<void>(i->player.setSpeed(c.speed));static_cast<void>(i->player.setLoopMode(c.loopMode));
            if(!i->player.advance(dt,scale))continue;apply(e,*i);
            for(const auto& event:i->player.events())if(result.size()<4096)result.push_back({e,event,i->generation});else ++dropped_;
        }
        for(auto it=instances_.begin();it!=instances_.end();) {
            if(live.contains(it->first)){++it;continue;}
            Scene::Entity e{it->first};if(scene_.hasComponent<Scene::SpriteComponent>(e))restore(e,it->second);
            it=instances_.erase(it);
        }
        return result;
    }
    void clear(){for(auto& [id,i]:instances_)if(scene_.hasComponent<Scene::SpriteComponent>({id}))restore({id},i);instances_.clear();}
    void release(Scene::Entity entity) {
        const auto found=instances_.find(entity.id);
        if(found==instances_.end())return;
        if(scene_.hasComponent<Scene::SpriteComponent>(entity))restore(entity,found->second);
        instances_.erase(found);
    }
    [[nodiscard]] const std::string& lastError()const{return error_;}
    [[nodiscard]] std::size_t instanceCount()const{return instances_.size();}
    [[nodiscard]] std::uint64_t droppedEvents()const{std::uint64_t total=dropped_;for(const auto& [id,i]:instances_)total+=i.player.droppedEvents();return total;}
private:
    Instance* sync(Scene::Entity e) {
        if(!scene_.hasComponent<Scene::AnimatorComponent>(e)||!scene_.hasComponent<Scene::SpriteComponent>(e)||!provider_
            ||(graphOwnsSprite_&&graphOwnsSprite_(e)))return nullptr;
        const auto& c=scene_.getComponent<Scene::AnimatorComponent>(e);
        if(!Scene::validAnimator(c)||!c.animationAsset.isValid()){release(e);return nullptr;}
        const auto previous=instances_.find(e.id);
        if(previous!=instances_.end()&&previous->second.resource!=c.animationAsset)release(e);
        auto asset=provider_(c.animationAsset,error_);if(!asset)return nullptr;
        if(!instances_.contains(e.id)&&instances_.size()>=10000){error_="Animator instance limit exceeded";return nullptr;}
        auto& i=instances_[e.id];
        if(i.resource!=c.animationAsset||i.asset!=asset||i.initial!=c.initialState) {
            if(c.initialState<0||!i.player.bind(asset,std::size_t(c.initialState))){error_="Animator initial state is unavailable";return nullptr;}
            if(!i.asset){const auto& sprite=scene_.getComponent<Scene::SpriteComponent>(e);i.baseTexture=sprite.textureAsset;i.baseUv=sprite.uvRect;}
            i.resource=c.animationAsset;i.asset=std::move(asset);i.initial=c.initialState;i.generation=++generation_;
            i.player.setPaused(c.paused);static_cast<void>(i.player.setSpeed(c.speed));static_cast<void>(i.player.setLoopMode(c.loopMode));
        }
        return &i;
    }
    void apply(Scene::Entity e,const Instance& i){const auto sample=i.player.sample();auto& sprite=scene_.getComponent<Scene::SpriteComponent>(e);sprite.textureAsset=sample.texture;sprite.uvRect=sample.uvRect;}
    void restore(Scene::Entity e,const Instance& i){auto& sprite=scene_.getComponent<Scene::SpriteComponent>(e);sprite.textureAsset=i.baseTexture;sprite.uvRect=i.baseUv;}
    Scene::Scene& scene_;FlipbookProvider provider_;std::function<bool(Scene::Entity)> graphOwnsSprite_;
    std::map<Core::Uuid,Instance> instances_;std::string error_;std::uint64_t dropped_=0,generation_=0;
};

AnimatorSystem::AnimatorSystem(Scene::Scene& scene,FlipbookProvider provider,std::function<bool(Scene::Entity)> graphOwnsSprite)
    :impl_(std::make_unique<Impl>(scene,std::move(provider),std::move(graphOwnsSprite))){}
AnimatorSystem::~AnimatorSystem()=default;
bool AnimatorSystem::play(Scene::Entity e,std::string_view name,bool restart){return impl_->play(e,name,restart);}
bool AnimatorSystem::seek(Scene::Entity e,double time){return impl_->seek(e,time);}
Sample AnimatorSystem::sample(Scene::Entity e){return impl_->sample(e);}
bool AnimatorSystem::current(const EntityEvent& e)const{return impl_->current(e);}
std::vector<EntityEvent> AnimatorSystem::advance(double dt,double scale){return impl_->advance(dt,scale);}
void AnimatorSystem::clear(){impl_->clear();}
void AnimatorSystem::release(Scene::Entity entity){impl_->release(entity);}
const std::string& AnimatorSystem::lastError()const{return impl_->lastError();}
std::size_t AnimatorSystem::instanceCount()const{return impl_->instanceCount();}
std::uint64_t AnimatorSystem::droppedEvents()const{return impl_->droppedEvents();}
}
