#include <Arc/Core/Uuid.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Project/ProjectContext.h>
#include <Arc/Scene/Scene.h>
#include <Arc/Scripting/ProjectScriptRuntime.h>

#include <catch2/catch_test_macros.hpp>
#include <glm/gtc/epsilon.hpp>

// Kept in this translation unit so the existing build needs no CMake reconfiguration.
#include "performance/SceneBaseline.inl"
#include "SceneWorldTransformTests.inl"
#include "SceneScriptIndexTests.inl"
#include "ScenePhysicsTests.inl"
#include "EditorGroundGridTests.inl"
#include "PhysicsDebugDrawTests.inl"
#include "SpatialOrthographicDecorationTests.inl"
#include "Gizmo9ATests.inl"
#include "performance/SpriteOrderTests.inl"
#include "RenderSnapshotTests.inl"

TEST_CASE("Measure deterministic recording overhead for ten thousand entities", "[.replay-performance]")
{
    if (!std::getenv("ARC_SCENE_BASELINE_DIR")) SKIP("Opt-in replay measurements");
#ifndef NDEBUG
    FAIL("Replay performance measurements require Release");
#else
    using namespace Arc;
    using namespace SceneBaseline;
    constexpr double step = 1.0 / 60.0;
    auto root = outputDirectory();
    Project::ProjectDefinition definition;
    definition.name = "Replay Performance";
    definition.projectId = {102, 1};
    Project::ProjectContext project(definition, root / "ReplayPerformance.arcproj");
    Assets::AssetRegistry assets;
    Scene::Scene normal;
    {
        auto batch = normal.batchEntityChanges(10000);
        for (std::uint64_t i = 1; i <= 10000; ++i) static_cast<void>(normal.createEntityWithId({101, i}));
    }
    Scene::Scene deterministic = normal;
    Scripting::ProjectScriptRuntime legacy(normal, project, assets);
    Scripting::ProjectScriptRuntime recorder(deterministic, project, assets);
    std::string error;
    REQUIRE(recorder.recordReplay(17, step, "performance-same-build", error));
    REQUIRE(legacy.start());
    REQUIRE(recorder.start());
    Runtime::InputState input;
    std::ofstream csv(root / "replay-performance.csv");
    csv << "round,stage,us,main_allocations,main_bytes\n";
    for (std::size_t i = 0; i < 40; ++i) {
        auto baseline = measure([&] { legacy.fixedUpdate(step); legacy.update(step); });
        Runtime::ReplayStep result;
        auto recorded = measure([&] { result = recorder.recordTick(input); });
        REQUIRE(result.status == Runtime::ReplayStepStatus::Processed);
        if (i < 10) continue;
        for (const auto& [stage, sample] : {std::pair{"normal", baseline}, std::pair{"record", recorded}})
            csv << i << ',' << stage << ',' << sample.us << ',' << sample.allocations << ',' << sample.bytes << '\n';
    }
    REQUIRE(recorder.recordedReplay()->save(root / "performance.arcreplay", error));
    REQUIRE(Scene::SceneSerializer::serialize(normal) == Scene::SceneSerializer::serialize(deterministic));
#endif
}

TEST_CASE("A4 follow-up measures sparse camera queries and instance column traversal", "[.ecs-performance]")
{
    using namespace Arc::Scene;
    using namespace SceneBaseline;
    if (!std::getenv("ARC_SCENE_BASELINE_DIR")) SKIP("Opt-in ECS measurements");
#ifndef NDEBUG
    FAIL("ECS measurements require Release");
#else
    const auto directory = outputDirectory();
    std::ofstream csv(directory / "ecs.csv");
    csv << "round,stage,us,cpp_allocations,cpp_bytes\n";
    Arc::Scene::Scene scene;
    auto batch = scene.batchEntityChanges(10000);
    const auto owner = scene.createEntityWithId({60, 10001});
    auto& pool = scene.addInstancePool(owner, {61, 1});
    pool.reserve(10000);
    for (std::uint64_t index = 0; index < 10000; ++index) {
        const auto entity = scene.createEntityWithId({60, index + 1});
        if (index % 100 == 0) scene.addComponent<CameraComponent>(entity);
        pool.append({float(index), 0, 0});
    }
    batch.finish();
    for (int round = 0; round < 90; ++round) {
        auto sample = [&](const char* stage, auto&& run) {
            const auto result = measure(run);
            if (round >= 10) csv << round << ',' << stage << ',' << result.us << ','
                << result.allocations << ',' << result.bytes << '\n';
            return result;
        };
        sample("cameraEntityScan", [&] {
            std::size_t count = 0;
            for (const auto entity : scene.borrowEntities())
                if (scene.hasComponent<CameraComponent>(entity))
                    count += scene.getComponent<CameraComponent>(entity).primary;
            sink = double(count);
        });
        const auto query = sample("cameraSparseQuery", [&] {
            std::size_t count = 0;
            for (const auto entity : scene.query<CameraComponent>()) count += scene.getComponent<CameraComponent>(entity).primary;
            sink = double(count);
        });
        REQUIRE(query.allocations == 0);
        const auto columns = sample("instancePositionColumn", [&] {
            double sum = 0;
            for (const auto position : pool.positions()) sum += position.x;
            sink = sum;
        });
        REQUIRE(columns.allocations == 0);
    }
    REQUIRE(csv.good());
#endif
}

TEST_CASE("Measure Scene spatial 3D baseline", "[.spatial-performance]")
{
    using namespace Arc::Scene;
    const char* target=std::getenv("ARC_SPATIAL_BASELINE_DIR");if(!target)SKIP("Opt-in spatial baseline");
    const std::filesystem::path directory(target);
    REQUIRE(directory.is_absolute());REQUIRE(directory.native().front()==L'D');REQUIRE_FALSE(std::filesystem::exists(directory));
    std::filesystem::create_directories(directory);
    std::ofstream csv(directory/"spatial-matrices.csv");csv<<"entities,mode,run,frame,us,computed\n";
    for(const int count:{1000,10000}) for(const bool full:{true,false}) for(int run=0;run<3;++run) {
        Scene scene;auto batch=scene.batchEntityChanges(count);
        std::vector<Entity> entities;entities.reserve(count);
        for(int i=0;i<count;++i) {
            const auto e=scene.createEntityWithId({0x8abc,static_cast<uint64_t>(i+1)});entities.push_back(e);
            auto& t=scene.getComponent<TransformComponent>(e);t.translation={float(i%31)*0.01F,float(i%7)*0.01F,float(i%11)*0.01F};
            t.rotation=glm::angleAxis(0.01F,glm::normalize(glm::vec3(1,2,3)));t.scale={1.001F,0.999F,1.002F};
            if(i%256)t.parent=entities[i-1].id;
        }
        batch.finish();
        for(int frame=-5;frame<60;++frame) {
            for(int i=count-count/100;i<count;++i)scene.getComponent<TransformComponent>(entities[i]).translation.z+=0.001F;
            const auto begin=std::chrono::steady_clock::now();
            auto view=scene.synchronizeWorldTransforms(full?Scene::WorldTransformUpdate::Full:Scene::WorldTransformUpdate::ReuseUnchanged);
            const auto us=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-begin).count();
            if(frame>=0)csv<<count<<','<<(full?"full":"reuse")<<','<<run<<','<<frame<<','<<us<<','<<view.computedMatrixCount()<<'\n';
            REQUIRE(std::isfinite(view.matrix(entities.back())[3].z));
        }
    }
    REQUIRE(csv.good());
}

TEST_CASE("Spatial rays hit transformed Sprite planes and world writes reject shear atomically", "[scene][spatial]")
{
    using namespace Arc::Scene;Scene scene;
    const auto parent=scene.createEntity(),child=scene.createEntity();
    auto& p=scene.getComponent<TransformComponent>(parent);p.translation={1,2,-8};p.rotation=glm::angleAxis(0.4F,glm::vec3(0,1,0));p.scale={2,2,2};
    REQUIRE(scene.setParent(child,parent));scene.addComponent<SpriteComponent>(child).depthMode=1;
    CameraComponent c;c.projectionMode=1;c.nearPlane=0.1F;c.farPlane=100;
    const ViewportMetrics viewport{1600,800,2};const auto camera=cameraMatrices(c,glm::mat4(1),viewport,false);
    auto point=worldToScreen(camera,viewport,glm::vec3(scene.worldTransform(child)[3]));REQUIRE(point);
    CHECK(raycastSprites(scene,camera,viewport,{point->x,point->y})==child);
    scene.getComponent<SpriteComponent>(child).doubleSided=false;
    scene.getComponent<TransformComponent>(child).scale.x=-1;
    CHECK_FALSE(raycastSprites(scene,camera,viewport,{point->x,point->y}));
    scene.getComponent<SpriteComponent>(child).doubleSided=true;
    CHECK(raycastSprites(scene,camera,viewport,{point->x,point->y})==child);
    scene.getComponent<TransformComponent>(child).scale.x=1;
    CHECK_FALSE(raycastSprites(scene,camera,viewport,{-1000,-1000}));
    auto world=scene.worldTransformComponents(child);world.translation.x+=2;
    REQUIRE(scene.setWorldTransform(child,world));CHECK(std::abs(scene.worldTransform(child)[3].x-3)<1e-4F);
    p.scale={2,3,4};scene.getComponent<TransformComponent>(child).rotation=glm::angleAxis(0.5F,glm::vec3(0,0,1));
    REQUIRE_THROWS(scene.worldTransformComponents(child));
    const auto before=scene.getComponent<TransformComponent>(child);
    TransformComponent desired;desired.rotation=glm::angleAxis(0.8F,glm::vec3(1,0,0));
    std::string error;REQUIRE_FALSE(scene.setWorldTransform(child,desired,&error));
    CHECK(scene.getComponent<TransformComponent>(child).translation==before.translation);
    CHECK(scene.getComponent<TransformComponent>(child).rotation==before.rotation);
}

TEST_CASE("Camera projection and logical pixel rays agree for ortho perspective DPI and both depth conventions", "[scene][spatial][camera]")
{
    using namespace Arc::Scene;
    for(int mode:{0,1}) for(bool no:{false,true}) for(float ratio:{1.0F,1.5F,2.0F}) {
        CameraComponent c; c.projectionMode=mode; c.nearPlane=0.1F; c.farPlane=100;
        const ViewportMetrics v{1600,800,ratio};
        const auto camera=cameraMatrices(c,glm::mat4(1),v,no);
        const glm::vec3 world{1,1,-5};
        const auto screen=worldToScreen(camera,v,world); REQUIRE(screen);
        const auto ray=screenToWorldRay(camera,v,{screen->x,screen->y}); REQUIRE(ray);
        const float t=(-5-ray->origin.z)/ray->direction.z;
        CHECK(glm::length(ray->origin+t*ray->direction-world)<0.001F);
        const auto near=worldToScreen(camera,v,{0,0,-c.nearPlane}); REQUIRE(near); CHECK(std::abs(near->z)<1e-4F);
        const auto far=worldToScreen(camera,v,{0,0,-c.farPlane}); REQUIRE(far); CHECK(std::abs(far->z-1)<1e-4F);
        CHECK_FALSE(screenToWorldRay(camera,{0,800,ratio},{0,0}));
        if(mode==1) CHECK_FALSE(worldToScreen(camera,v,{0,0,1}));
        const auto moved=glm::translate(glm::mat4(1),glm::vec3(2,3,4))*glm::mat4_cast(glm::angleAxis(0.6F,glm::vec3(0,1,0)));
        const auto rotated=cameraMatrices(c,moved,v,no);
        const auto point=glm::vec3(moved*glm::vec4(world,1));
        const auto pixel=worldToScreen(rotated,v,point); REQUIRE(pixel);
        CHECK(glm::length(*pixel-*screen)<0.001F);
    }
    CameraComponent old;
    const auto legacy=cameraMatrices(old,glm::mat4(1),{800,400,1},false);
    const auto center=worldToScreen(legacy,{800,400,1},{0,0,0}); REQUIRE(center);
    CHECK(center->x==400); CHECK(center->y==200);
    old.projectionMode=1; REQUIRE_THROWS(cameraMatrices(old,glm::mat4(1),{800,400,1},false));
    old.nearPlane=0.1F; old.farPlane=100;
    REQUIRE_THROWS(cameraMatrices(old,glm::mat4(0),{800,400,1},false));
}

TEST_CASE("Spatial Sprite draw order preserves transparent distance and legacy layers with full parent matrices", "[scene][spatial][sprite]")
{
    using namespace Arc::Scene;
    Scene scene;
    const auto solid=scene.createEntity(), near=scene.createEntity(), far=scene.createEntity(), legacy=scene.createEntity();
    for(auto e:{solid,near,far,legacy}) scene.addComponent<SpriteComponent>(e);
    scene.getComponent<SpriteComponent>(solid).depthMode=1; scene.getComponent<SpriteComponent>(solid).alphaMode=0;
    scene.getComponent<SpriteComponent>(near).depthMode=1; scene.getComponent<SpriteComponent>(far).depthMode=1;
    scene.getComponent<TransformComponent>(near).translation.z=-3;
    scene.getComponent<TransformComponent>(far).translation.z=-10;
    scene.getComponent<SpriteComponent>(near).layer=-100;
    const auto parent=scene.createEntity(); auto& p=scene.getComponent<TransformComponent>(parent);
    p.translation={1,2,3}; p.rotation=glm::angleAxis(0.9F,glm::vec3(1,0,0)); p.scale={2,3,4};
    REQUIRE(scene.setParent(solid,parent));
    auto matrices=scene.synchronizeWorldTransforms();
    const auto order=spriteDrawOrder(scene,matrices,glm::mat4(1));
    REQUIRE(order==std::vector<Entity>{solid,far,near,legacy});
    auto sprite=scene.getComponent<SpriteComponent>(solid); sprite.size={2,5};
    const auto model=spriteModel(sprite,matrices.matrix(solid),glm::mat4(1));
    const auto expected=matrices.matrix(solid)*glm::vec4(1,2.5F,0,1);
    CHECK(glm::length(model*glm::vec4(0.5F,0.5F,0,1)-expected)<1e-4F);
    sprite.billboard=true;
    const auto billboard=spriteModel(sprite,matrices.matrix(solid),glm::mat4(1));
    CHECK(billboard[1].z==0); CHECK(billboard[3]==model[3]);
    sprite.alphaCutoff=2; CHECK_FALSE(validSprite(sprite));
}

TEST_CASE("Spatial transforms compose full TRS and detect direct Z quaternion writes", "[scene][spatial]")
{
    using namespace Arc::Scene;
    Scene scene;
    const auto parent=scene.createEntity(), child=scene.createEntity();
    auto& p=scene.getComponent<TransformComponent>(parent);
    p.translation={1,2,3}; p.rotation=glm::angleAxis(0.7F,glm::normalize(glm::vec3(1,2,3))); p.scale={2,3,4};
    auto& c=scene.getComponent<TransformComponent>(child);
    c.translation={4,5,6}; c.rotation=glm::angleAxis(-0.4F,glm::vec3(1,0,0));
    REQUIRE(scene.setParent(child,parent));
    const auto check=[&] {
        const auto expected=scene.localTransform(parent)*scene.localTransform(child);
        const auto actual=scene.worldTransform(child);
        auto view=scene.synchronizeWorldTransforms(Scene::WorldTransformUpdate::ReuseUnchanged);
        for(int col=0;col<4;++col) for(int row=0;row<4;++row) {
            CHECK(std::abs(actual[col][row]-expected[col][row])<1e-4F);
            CHECK(std::abs(view.matrix(child)[col][row]-expected[col][row])<1e-4F);
        }
    };
    check(); p.translation.z+=7; check(); p.rotation.x+=0.1F; check(); c.scale.z=8; check();
    Scene copy=scene;
    copy.getComponent<TransformComponent>(parent).translation.z+=10;
    CHECK(copy.worldTransform(child)[3].z!=scene.worldTransform(child)[3].z);
    auto invalid=p; invalid.rotation={0,0,0,0};
    REQUIRE_FALSE(scene.setTransform(parent,invalid));
    CHECK(p.rotation!=invalid.rotation);
    invalid=p; invalid.translation.z=std::numeric_limits<float>::infinity();
    REQUIRE_FALSE(scene.setTransform(parent,invalid));
    p.rotation={0,0,0,0}; REQUIRE_THROWS(scene.worldTransform(child));
    REQUIRE_THROWS(scene.synchronizeWorldTransforms(Scene::WorldTransformUpdate::ReuseUnchanged));
    p.rotation=glm::quat(1,0,0,0); check();
    REQUIRE(scene.destroyEntity(parent)); CHECK_FALSE(scene.isAlive(child));
}

TEST_CASE("Spatial attachments preserve world or local and fail atomically for shear singularity cycles", "[scene][spatial]")
{
    using namespace Arc::Scene;
    Scene scene;
    const auto parent=scene.createEntity(), child=scene.createEntity();
    auto& p=scene.getComponent<TransformComponent>(parent);
    auto& c=scene.getComponent<TransformComponent>(child);
    p.translation={2,3,4}; p.rotation=glm::angleAxis(0.4F,glm::vec3(1,0,0)); p.scale={2,2,2};
    c.translation={5,6,7}; c.rotation=glm::angleAxis(0.3F,glm::vec3(0,1,0));
    const auto world=scene.worldTransform(child);
    const auto checkWorld=[&] { const auto actual=scene.worldTransform(child);
        for(int col=0;col<4;++col) for(int row=0;row<4;++row) CHECK(std::abs(actual[col][row]-world[col][row])<1e-4F); };
    std::string error;
    REQUIRE(scene.setParent(child,parent,Scene::AttachmentRule::KeepWorld,&error)); checkWorld();
    REQUIRE(scene.setParent(child,{},Scene::AttachmentRule::KeepWorld,&error)); checkWorld();
    p.scale={-2,2,2};
    REQUIRE(scene.setParent(child,parent,Scene::AttachmentRule::KeepWorld,&error)); checkWorld();
    REQUIRE(scene.setParent(child,{},Scene::AttachmentRule::KeepWorld,&error)); checkWorld();
    const auto before=c;
    p.scale={0,1,1};
    REQUIRE_FALSE(scene.setParent(child,parent,Scene::AttachmentRule::KeepWorld,&error));
    CHECK_FALSE(error.empty()); CHECK(c.translation==before.translation); CHECK(c.parent==before.parent); CHECK(c.rotation==before.rotation);
    p.scale={2,3,4};
    REQUIRE_FALSE(scene.setParent(child,parent,Scene::AttachmentRule::KeepWorld,&error));
    CHECK(c.rotation==before.rotation); CHECK(c.scale==before.scale);
    REQUIRE(scene.setParent(child,parent));
    CHECK(c.translation==before.translation); CHECK(c.rotation==before.rotation);
    REQUIRE_FALSE(scene.setParent(parent,child)); REQUIRE_FALSE(scene.setParent(child,child));
    REQUIRE_FALSE(scene.setParent(child,Entity{Arc::Core::Uuid::generate()}));
}

TEST_CASE("UUIDs round-trip through their stable text form", "[scene][uuid]")
{
    const Arc::Core::Uuid id = Arc::Core::Uuid::generate();
    const auto parsed = Arc::Core::Uuid::parse(id.toString());

    REQUIRE(id.isValid());
    REQUIRE(parsed.has_value());
    REQUIRE(*parsed == id);
    REQUIRE_FALSE(Arc::Core::Uuid::parse("not-a-uuid").has_value());
}

TEST_CASE("Scenes own entity and component lifetimes", "[scene]")
{
    Arc::Scene::Scene scene("Lifecycle");
    const Arc::Scene::Entity entity = scene.createEntity("Camera");

    REQUIRE(scene.isAlive(entity));
    REQUIRE(scene.entityName(entity) == "Camera");
    REQUIRE(scene.hasComponent<Arc::Scene::TransformComponent>(entity));
    REQUIRE_FALSE(scene.hasComponent<Arc::Scene::CameraComponent>(entity));

    auto& camera = scene.addComponent<Arc::Scene::CameraComponent>(entity);
    camera.primary = true;
    REQUIRE(scene.getComponent<Arc::Scene::CameraComponent>(entity).primary);
    REQUIRE(scene.removeComponent<Arc::Scene::CameraComponent>(entity));
    REQUIRE_FALSE(scene.removeComponent<Arc::Scene::CameraComponent>(entity));
    REQUIRE_FALSE(scene.removeComponent<Arc::Scene::TransformComponent>(entity));

    REQUIRE(scene.destroyEntity(entity));
    REQUIRE_FALSE(scene.isAlive(entity));
    REQUIRE(scene.entityCount() == 0);
}

TEST_CASE("Parent transforms compose and parent destruction cascades", "[scene][transform]")
{
    Arc::Scene::Scene scene;
    const Arc::Scene::Entity parent = scene.createEntity("Parent");
    const Arc::Scene::Entity child = scene.createEntity("Child");

    scene.getComponent<Arc::Scene::TransformComponent>(parent).translation = {3.0F, 4.0F, 0};
    scene.getComponent<Arc::Scene::TransformComponent>(child).translation = {2.0F, 1.0F, 0};
    REQUIRE(scene.setParent(child, parent));
    REQUIRE_FALSE(scene.setParent(parent, child));

    const glm::mat4 world = scene.worldTransform(child);
    REQUIRE(glm::epsilonEqual(world[3][0], 5.0F, 0.0001F));
    REQUIRE(glm::epsilonEqual(world[3][1], 5.0F, 0.0001F));

    REQUIRE(scene.destroyEntity(parent));
    REQUIRE_FALSE(scene.isAlive(parent));
    REQUIRE_FALSE(scene.isAlive(child));
}

TEST_CASE("Scene snapshots and immediate transform reads preserve value semantics", "[scene][baseline]")
{
    using namespace Arc::Scene;
    Scene source("Value baseline");
    auto parent = source.createEntityWithId({0x55, 1}, "Parent");
    auto child = source.createEntityWithId({0x55, 2}, "Child");
    REQUIRE(source.setParent(child, parent));
    auto& retainedParent = source.getComponent<TransformComponent>(parent);
    retainedParent.translation = {3, 4, 0};
    auto snapshot = source.entities();
    Scene copy = source;
    retainedParent.translation.x = 9;
    REQUIRE(source.worldTransform(child)[3].x == 9);
    REQUIRE(copy.worldTransform(child)[3].x == 3);
    auto& retainedChild = source.getComponent<TransformComponent>(child);
    retainedChild.parent.reset();
    REQUIRE(source.worldTransform(child)[3].x == 0);
    retainedChild.parent = parent.id;
    REQUIRE(source.worldTransform(child)[3].x == 9);
    Scene assigned;
    assigned = copy;
    Scene moved = std::move(copy);
    moved.getComponent<TransformComponent>(parent).translation.x = 12;
    REQUIRE(moved.worldTransform(child)[3].x == 12);
    REQUIRE(assigned.worldTransform(child)[3].x == 3);
    REQUIRE(source.destroyEntity(parent));
    REQUIRE(snapshot == std::vector<Entity>{parent, child});
    REQUIRE(assigned.isAlive(child));
}

TEST_CASE("Ordered entity snapshots survive interleaved insertions and subtree deletion", "[scene][traversal]")
{
    using namespace Arc::Scene;
    Scene scene;
    const Entity a = scene.createEntityWithId({1, 30});
    const Entity b = scene.createEntityWithId({1, 10});
    const Entity c = scene.createEntityWithId({1, 20});
    REQUIRE(scene.entities() == std::vector<Entity>{b, c, a});
    const auto snapshot = scene.entities();
    REQUIRE(scene.setParent(c, b));
    REQUIRE(scene.destroyEntity(b));
    const Entity d = scene.createEntityWithId({1, 15});
    REQUIRE(scene.entities() == std::vector<Entity>{d, a});
    REQUIRE(snapshot == std::vector<Entity>{b, c, a});
    REQUIRE_THROWS_AS(scene.createEntityWithId(a.id), std::logic_error);
    REQUIRE_THROWS_AS(scene.createEntityWithId({}), std::invalid_argument);
    REQUIRE(scene.entityCount() == 2);
    REQUIRE(scene.destroyEntity(a)); REQUIRE(scene.destroyEntity(d));
    REQUIRE(scene.borrowEntities().empty());
    REQUIRE_FALSE(scene.destroyEntity(d));
    REQUIRE(scene.createEntityWithId(b.id) == b);
    REQUIRE(scene.entities() == std::vector<Entity>{b});
}

TEST_CASE("Borrowed entity traversal guards membership and Scene replacement", "[scene][traversal]")
{
    using namespace Arc::Scene;
    static_assert(!std::is_copy_constructible_v<Scene::EntityView>);
    static_assert(std::is_const_v<std::remove_reference_t<decltype(*std::declval<Scene::EntityView>().begin())>>);
    Scene scene;
    { auto capacity = scene.batchEntityChanges(8); } // Reject insertion even without reallocation.
    auto entity = scene.createEntityWithId({1, 1});
    Scene replacement;
    {
        auto outer = scene.borrowEntities();
        {
            auto inner = scene.borrowEntities();
            auto moved = std::move(inner);
            REQUIRE(inner.empty());
            REQUIRE(moved.front() == entity);
            REQUIRE_THROWS_AS(scene.createEntity(), std::logic_error);
            REQUIRE_THROWS_AS(scene.destroyEntity(entity), std::logic_error);
            REQUIRE_THROWS_AS(scene.batchEntityChanges(10), std::logic_error);
            REQUIRE_THROWS_AS(scene = replacement, std::logic_error);
            REQUIRE_THROWS_AS(scene = std::move(replacement), std::logic_error);
            REQUIRE_THROWS_AS(replacement = std::move(scene), std::logic_error);
            REQUIRE_THROWS_AS(Scene(std::move(scene)), std::logic_error);
            scene.getComponent<TransformComponent>(entity).translation.x = 7;
            scene.addComponent<SpriteComponent>(entity);
            REQUIRE(scene.removeComponent<SpriteComponent>(entity));
            Scene independent(scene);
            REQUIRE(independent.destroyEntity(entity));
            REQUIRE(scene.worldTransform(entity)[3].x == 7);
        }
        REQUIRE_THROWS_AS(scene.destroyEntity(entity), std::logic_error);
        REQUIRE(outer.size() == 1);
    }
    try
    {
        for (auto current : scene.borrowEntities()) static_cast<void>(scene.destroyEntity(current));
        FAIL("Structural mutation should have failed");
    }
    catch (const std::logic_error&) {}
    REQUIRE(scene.destroyEntity(entity)); // Exception and moved/nested guards released their counts.
    REQUIRE(scene.entityCount() == 0);
    REQUIRE(replacement.entityCount() == 0);
}

TEST_CASE("Entity batches sort once at their boundary and preserve snapshots during collection", "[scene][traversal]")
{
    using namespace Arc::Scene;
    Scene scene;
    auto existing = scene.createEntityWithId({1, 40});
    {
        auto batch = scene.batchEntityChanges(4);
        auto first = scene.createEntityWithId({1, 30});
        {
            auto nested = scene.batchEntityChanges(2);
            auto moved = std::move(nested);
            auto second = scene.createEntityWithId({1, 10});
            REQUIRE_THROWS_AS(scene.borrowEntities(), std::logic_error);
            REQUIRE(scene.entities() == std::vector<Entity>{second, first, existing});
            Scene independent = scene; // Copying a collecting scene does not inherit its scope.
            REQUIRE(independent.borrowEntities().size() == 3);
            REQUIRE_THROWS_AS(Scene(std::move(scene)), std::logic_error);
            REQUIRE_THROWS_AS(scene = independent, std::logic_error);
            REQUIRE_THROWS_AS(scene.createEntityWithId(second.id), std::logic_error);
        }
        auto third = scene.createEntityWithId({1, 20});
        REQUIRE(scene.destroyEntity(first)); // Removal from a currently unsorted batch.
        REQUIRE(scene.setParent(third, existing));
        REQUIRE_THROWS_AS(scene.borrowEntities(), std::logic_error);
        batch.finish(); batch.finish();
        REQUIRE(scene.entities() == std::vector<Entity>{Entity{{1, 10}}, third, existing});
        REQUIRE(scene.borrowEntities().size() == 3);
    }
    try
    {
        auto batch = scene.batchEntityChanges(2);
        static_cast<void>(scene.createEntityWithId({1, 5}));
        throw std::runtime_error("test unwind");
    }
    catch (const std::runtime_error&) {}
    auto view = scene.borrowEntities();
    REQUIRE(view.size() == 4);
    REQUIRE(view.front().id == Arc::Core::Uuid{1, 5});
}

TEST_CASE("Copied and moved entity indexes remain independent and reusable", "[scene][traversal]")
{
    using namespace Arc::Scene;
    Scene source;
    auto first = source.createEntityWithId({1, 2});
    auto second = source.createEntityWithId({1, 1});
    Scene copied;
    { auto borrow = source.borrowEntities(); copied = source; }
    Scene moved(std::move(source));
    REQUIRE(source.entityCount() == 0);
    REQUIRE(source.borrowEntities().empty());
    REQUIRE(source.createEntityWithId({2, 1}).id == Arc::Core::Uuid{2, 1});
    Scene assigned;
    assigned = std::move(moved);
    REQUIRE(moved.borrowEntities().empty());
    REQUIRE(assigned.destroyEntity(first));
    REQUIRE(copied.entities() == std::vector<Entity>{second, first});
    REQUIRE(assigned.entities() == std::vector<Entity>{second});
    copied = copied;
    copied = std::move(copied);
    REQUIRE(copied.entityCount() == 2);
}

TEST_CASE("Borrowed steady traversal reuses storage without C++ allocation", "[scene][traversal][performance]")
{
    using namespace Arc::Scene;
    for (std::size_t count : {1000U, 10000U})
    {
        Scene scene;
        {
            auto batch = scene.batchEntityChanges(count);
            for (std::size_t i = count; i-- > 0;)
                static_cast<void>(scene.createEntityWithId({1, i + 1}));
        }
        const auto sample = SceneBaseline::measure([&] {
            std::uint64_t checksum = 0;
            for (int repeat = 0; repeat < 10; ++repeat)
                for (auto entity : scene.borrowEntities()) checksum += entity.id.low();
            SceneBaseline::sink = static_cast<double>(checksum);
        });
        REQUIRE(sample.allocations == 0);
        REQUIRE(sample.bytes == 0);
        REQUIRE(SceneBaseline::sink == static_cast<double>(5 * count * (count + 1)));
        const auto snapshot = SceneBaseline::measure([&] {
            auto values = scene.entities();
            SceneBaseline::sink = static_cast<double>(values.back().id.low());
        });
#ifdef NDEBUG
        REQUIRE(snapshot.allocations == 1);
        // MSVC's large vector allocation requests extra alignment/header bytes.
        REQUIRE(snapshot.bytes >= count * sizeof(Entity));
#else
        // MSVC's Debug vector also allocates an iterator proxy for the owned snapshot.
        REQUIRE(snapshot.allocations >= 1);
        REQUIRE(snapshot.bytes >= count * sizeof(Entity));
#endif
    }
    Scene reused;
    auto entity = reused.createEntityWithId({1, 1});
    const Entity* storage;
    { auto view = reused.borrowEntities(); storage = &view.front(); }
    REQUIRE(reused.destroyEntity(entity));
    static_cast<void>(reused.createEntityWithId({1, 2}));
    REQUIRE(&reused.borrowEntities().front() == storage); // Capacity survives removal to empty.
}

TEST_CASE("Script activation keeps snapshots across host structural callbacks", "[scene][scripting][traversal]")
{
    using namespace Arc;
    Scene::Scene scene;
    const Core::Uuid script{2, 1};
    auto first = scene.createEntityWithId({1, 1});
    auto removed = scene.createEntityWithId({1, 3});
    scene.addComponent<Scene::ScriptComponent>(first).scriptAsset = script;
    scene.addComponent<Scene::ScriptComponent>(removed).scriptAsset = script;
    bool changed = false;
    bool growOnReload = false;
    Scripting::ScriptEngine engine(scene, [&](Core::Uuid asset, Scripting::ScriptSource& source, std::string&) {
        source = {asset, "host-mutation.lua", "return {update=function() end}"};
        if (!changed)
        {
            changed = true;
            if (!scene.destroyEntity(removed)) return false;
            auto added = scene.createEntityWithId({1, 2});
            scene.addComponent<Scene::ScriptComponent>(added).scriptAsset = script;
        }
        if (std::exchange(growOnReload, false))
            for (std::uint64_t id = 4; id < 70; ++id)
                scene.addComponent<Scene::ScriptComponent>(scene.createEntityWithId({1, id}));
        return true;
    });
    REQUIRE(engine.start());
    REQUIRE(engine.instanceCount() == 1);
    engine.update(1.0 / 60);
    REQUIRE(engine.instanceCount() == 2);
    REQUIRE(engine.diagnostics().empty());
    growOnReload = true;
    REQUIRE(engine.reload(script));
    REQUIRE_FALSE(growOnReload);
    REQUIRE(engine.instanceCount() == 2);
    REQUIRE(engine.diagnostics().empty());
    engine.stop();
}

TEST_CASE("Scene copies rebuild only their own index at first enumeration", "[scene][cache]")
{
    using namespace Arc::Scene;
    Scene copy = [] {
        Scene original;
        auto a = original.createEntityWithId({1, 2});
        auto b = original.createEntityWithId({1, 1});
        original.getComponent<TransformComponent>(a).translation.x = 7;
        static_cast<void>(original.borrowEntities()); // Warm the source, then destroy it.
        return Scene(original);
    }();
    auto& retained = copy.getComponent<TransformComponent>(Entity{{1, 2}});
    const auto before = SceneBaseline::measure([&] {
        SceneBaseline::sink = static_cast<double>(copy.entityCount());
        retained.translation.x = 9;
        SceneBaseline::sink = copy.worldTransform(Entity{{1, 2}})[3].x;
    });
    REQUIRE(before.allocations == 0);
    const auto first = SceneBaseline::measure([&] {
        auto view = copy.borrowEntities();
        SceneBaseline::sink = static_cast<double>(view.back().id.low());
    });
    REQUIRE(first.allocations >= 1);
    REQUIRE(first.bytes >= 2 * sizeof(Entity));
    const auto warm = SceneBaseline::measure([&] {
        auto view = copy.borrowEntities();
        SceneBaseline::sink = static_cast<double>(view.size());
    });
    REQUIRE(warm.allocations == 0);
    REQUIRE(copy.entities() == std::vector<Entity>{Entity{{1, 1}}, Entity{{1, 2}}});
    REQUIRE(copy.worldTransform(Entity{{1, 2}})[3].x == 9);
}

TEST_CASE("Cold copied indexes survive writes batches and repeated assignment", "[scene][cache]")
{
    using namespace Arc::Scene;
    Scene source;
    const auto parent = source.createEntityWithId({1, 10});
    const auto child = source.createEntityWithId({1, 20});
    REQUIRE(source.setParent(child, parent));
    Scene cold = source;
    Scene secondCopy = cold; // Neither copy needs the source's derived index.
    REQUIRE(cold.destroyEntity(parent));
    REQUIRE(cold.createEntityWithId({1, 30}).id == Arc::Core::Uuid{1, 30});
    REQUIRE(cold.entities() == std::vector<Entity>{Entity{{1, 30}}});
    {
        auto batch = secondCopy.batchEntityChanges(3);
        static_cast<void>(secondCopy.createEntityWithId({1, 5}));
        REQUIRE(secondCopy.destroyEntity(child));
        // An early snapshot builds from the current primary data, not a stale copied list.
        REQUIRE(secondCopy.entities() == std::vector<Entity>{Entity{{1, 5}}, parent});
        static_cast<void>(secondCopy.createEntityWithId({1, 1}));
    }
    REQUIRE(secondCopy.borrowEntities().front().id == Arc::Core::Uuid{1, 1});
    REQUIRE(source.entityCount() == 2);
    secondCopy = source; // Drop a warm target index and rebuild from new primary data.
    REQUIRE(secondCopy.entities() == std::vector<Entity>{parent, child});
    Scene empty;
    secondCopy = empty;
    REQUIRE(secondCopy.borrowEntities().empty());
}

TEST_CASE("Scene moves transfer warm or cold cache ownership without sharing", "[scene][cache]")
{
    using namespace Arc::Scene;
    Scene source;
    auto entity = source.createEntityWithId({1, 1});
    const Entity* address;
    { auto view = source.borrowEntities(); address = &view.front(); }
    Scene warm(std::move(source));
    const auto transferred = SceneBaseline::measure([&] {
        auto view = warm.borrowEntities();
        SceneBaseline::sink = static_cast<double>(&view.front() == address);
    });
    REQUIRE(transferred.allocations == 0);
    REQUIRE(SceneBaseline::sink == 1);
    REQUIRE(source.borrowEntities().empty());
    REQUIRE(source.createEntityWithId({2, 1}).id == Arc::Core::Uuid{2, 1});
    Scene cold = warm;
    Scene moved;
    moved = std::move(cold);
    const auto first = SceneBaseline::measure([&] { auto view = moved.borrowEntities(); });
    REQUIRE(first.allocations >= 1);
    REQUIRE(cold.borrowEntities().empty());
    REQUIRE(moved.destroyEntity(entity));
    REQUIRE(warm.isAlive(entity));
    moved = std::move(warm);
    REQUIRE(&moved.borrowEntities().front() == address);
    REQUIRE(warm.borrowEntities().empty());
}

TEST_CASE("Failed lazy index rebuild leaves the Scene retryable and unborrowed", "[scene][cache]")
{
    using namespace Arc::Scene;
    Scene source;
    {
        auto batch = source.batchEntityChanges(1000);
        for (std::uint64_t i = 1; i <= 1000; ++i) static_cast<void>(source.createEntityWithId({1, i}));
    }
    const Entity entity{{1, 1}};
    for (std::size_t minimum : {0U, 4096U})
    {
        Scene cold = source;
        bool failed = false;
        {
            // Exercise both Debug proxy creation and the actual index data buffer.
            SceneBaselineAllocations::FailScope fail(minimum);
            try { auto view = cold.borrowEntities(); }
            catch (const std::bad_alloc&) { failed = true; }
        }
        REQUIRE(failed);
        REQUIRE(cold.entityCount() == 1000);
        // No half-built cache or leaked borrower can prevent subsequent membership changes.
        REQUIRE(cold.createEntityWithId({2, 1}).id == Arc::Core::Uuid{2, 1});
        REQUIRE(cold.borrowEntities().size() == 1001);
        REQUIRE(cold.destroyEntity(entity));
        REQUIRE(source.isAlive(entity));
    }
}
