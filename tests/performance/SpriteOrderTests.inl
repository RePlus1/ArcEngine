// Frozen pre-optimization production comparator, for order parity and diagnostic A/B.
namespace SpriteOrderTests {
using namespace Arc::Scene;
inline std::vector<Entity> reference(const Scene& scene, const Scene::WorldTransformView& transforms,
    const glm::mat4& view)
{
    std::vector<Entity> sprites;
    for(const auto e:scene.borrowEntities()) if(scene.hasComponent<SpriteComponent>(e)) {
        if(!validSprite(scene.getComponent<SpriteComponent>(e))) throw std::logic_error("Invalid Sprite drawing policy");
        sprites.push_back(e);
    }
    const auto group=[](const SpriteComponent& s) {return s.depthMode==0?2:(s.alphaMode==2?1:0);};
    std::ranges::sort(sprites,[&](Entity a,Entity b) {
        const auto& x=scene.getComponent<SpriteComponent>(a);const auto& y=scene.getComponent<SpriteComponent>(b);
        const int gx=group(x),gy=group(y);
        if(gx!=gy)return gx<gy;
        if(gx==1) {
            const float za=(view*transforms.matrix(a)[3]).z,zb=(view*transforms.matrix(b)[3]).z;
            if(za!=zb)return za<zb;
        }
        if(gx==2&&x.layer!=y.layer)return x.layer<y.layer;
        return a.id<b.id;
    });
    return sprites;
}
inline void populate(Scene& scene,std::size_t count,bool transparent)
{
    auto batch=scene.batchEntityChanges(count);
    for(std::size_t i=0;i<count;++i) {
        const auto e=scene.createEntityWithId({0x7a11,1+((i*7919)%count)});
        auto& sprite=scene.addComponent<SpriteComponent>(e);
        sprite.layer=static_cast<int>(i%13)-6;
        sprite.depthMode=transparent?1:0;sprite.alphaMode=transparent?2:0;
        scene.getComponent<TransformComponent>(e).translation.z=-static_cast<float>(i%71);
    }
}
}

TEST_CASE("Sprite sort keys preserve production order across policy and transform edits", "[scene][sprite-order]")
{
    using namespace SpriteOrderTests;
    Scene scene;populate(scene,1000,false);
    for(int frame=0;frame<4;++frame) {
        for(const auto e:scene.entities()) {
            auto& s=scene.getComponent<SpriteComponent>(e);
            s.depthMode=(e.id.low()+frame)%3==0?0:1;
            s.alphaMode=(e.id.low()+frame)%2==0?0:2;
            s.layer=static_cast<int>((e.id.low()+frame)%17)-8;
            scene.getComponent<TransformComponent>(e).translation.z=-static_cast<float>((e.id.low()+frame)%31);
        }
        auto matrices=scene.synchronizeWorldTransforms();
        const auto view=glm::rotate(glm::mat4(1),0.31F*frame,glm::vec3{0,1,0});
        CHECK(spriteDrawOrder(scene,matrices,view)==reference(scene,matrices,view));
    }
    Scene empty;
    auto matrices=empty.synchronizeWorldTransforms();
    CHECK(spriteDrawOrder(empty,matrices,glm::mat4(1)).empty());
}

TEST_CASE("Measure production sprite order with frozen comparator", "[.sprite-order-performance]")
{
    using namespace SpriteOrderTests;
    const char* destination=std::getenv("ARC_SPRITE_ORDER_PROFILE");
    if(!destination)SKIP("Opt-in production comparator diagnostic");
#ifndef NDEBUG
    FAIL("Release required");
#else
    const std::filesystem::path path(destination);
    REQUIRE(path.is_absolute());REQUIRE_FALSE(std::filesystem::exists(path));
    std::ofstream out(path);REQUIRE(out.good());out<<"entities,mode,round,implementation,us\n";
    for(const std::size_t count:{1000U,10000U})for(bool transparent:{false,true}) {
        Scene scene;populate(scene,count,transparent);
        auto matrices=scene.synchronizeWorldTransforms();
        const glm::mat4 view(1);
        REQUIRE(spriteDrawOrder(scene,matrices,view)==reference(scene,matrices,view));
        for(int round=-5;round<30;++round)for(int order=0;order<2;++order) {
            const bool candidate=(round+order)%2==0;
            const auto start=std::chrono::steady_clock::now();
            const auto result=candidate?spriteDrawOrder(scene,matrices,view):reference(scene,matrices,view);
            const double us=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count();
            REQUIRE(result.size()==count);
            if(round>=0)out<<count<<','<<(transparent?"transparent":"overlay")<<','<<round<<','
                <<(candidate?"candidate":"reference")<<','<<us<<'\n';
        }
    }
    REQUIRE(out.good());
#endif
}
