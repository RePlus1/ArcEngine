#include <Arc/Assets/Model.h>
#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/AssetFileOperations.h>
#include <Arc/Assets/AssetDatabaseSerializer.h>
#include <Arc/Assets/AssetScanner.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Assets/AssetImportService.h>
#include <Arc/Assets/AssetImportQueue.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/SceneCommands.h>
#include <Arc/Editor/AssistantPlan.h>
#include <Arc/Project/ProjectContext.h>
#include <Arc/Scene/Prefab.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Core/AtomicFile.h>
#include <Arc/Physics/ScenePhysics.h>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>
#include <fstream>
#include <atomic>
#include <chrono>
#include <iostream>
#include <cstdlib>
#include <thread>
#include <Arc/Physics/PhysicsWorld3D.h>
#include "models/ModelCollisionFixture.inl"
#include "models/ModelCollisionCenteringTests.inl"
#include "models/NativeModelCollisionTests.inl"

TEST_CASE("Model collision preview keeps offset bounds submeshes and collider material state", "[model-collision]")
{
    using namespace Arc;ModelCollisionFixture f;
    auto& old=f.services.editScene().addComponent<Scene::Collider3DComponent>(f.entity);old.friction=0.8F;old.trigger=true;old.mask=17;
    const auto original=Scene::SceneSerializer::serialize(f.services.editScene());
    auto preview=f.preview(Editor::ModelCollisionShape::BoundingBox,0);INFO(preview.message);REQUIRE(preview);
    CHECK(Scene::SceneSerializer::serialize(f.services.editScene())==original);CHECK_FALSE(std::filesystem::exists(f.project.assetsPath()/"Collisions"));
    CHECK(preview.inputVertices==8);CHECK(preview.inputTriangles==12);CHECK(preview.collider.points.size()==8);
    CHECK(preview.collider.friction==0.8F);CHECK(preview.collider.trigger);CHECK(preview.collider.mask==17);
    CHECK(preview.collider.offset==glm::vec3(2,1,-1));CHECK(preview.collider.rotation==glm::vec3(0));
    for(auto point:preview.collider.points){CHECK(point.x>=-1);CHECK(point.x<=1);}
    for(auto point:preview.geometry->vertices){CHECK(point.x>=1);CHECK(point.x<=3);}
    REQUIRE(f.apply(preview));CHECK(f.services.commandHistory().undoCount()==1);
    REQUIRE(f.services.undo());CHECK(Scene::SceneSerializer::serialize(f.services.editScene())==original);
    REQUIRE(f.services.redo());CHECK(f.services.editScene().getComponent<Scene::Collider3DComponent>(f.entity)==preview.collider);
}

TEST_CASE("Generated convex hulls preserve simple meshes and simplify curved inputs", "[model-collision]")
{
    using namespace Arc;ModelCollisionFixture f;
    auto preview=f.preview(Editor::ModelCollisionShape::ConvexHull);INFO(preview.message);REQUIRE(preview);
    CHECK(preview.inputVertices==16);CHECK(preview.collider.points.size()==8);REQUIRE(f.apply(preview));
    std::filesystem::create_directories(f.project.assetsPath()/"LowPoly");
    std::filesystem::copy_file(f.project.assetsPath()/"cubes.bin",f.project.assetsPath()/"LowPoly/cubes.bin");
    nlohmann::json lowModel;{std::ifstream input(f.project.assetsPath()/"cubes.gltf");input>>lowModel;}
    const auto primitive=lowModel["meshes"][0]["primitives"][0];lowModel["meshes"][0]["primitives"]=nlohmann::json::array({primitive});
    {std::ofstream output(f.project.assetsPath()/"LowPoly/cubes.gltf");output<<lowModel;}
    REQUIRE(Assets::AssetScanner(f.project.assetsPath(),f.assets).scan().succeeded());
    const auto low=f.assets.find(std::filesystem::path("LowPoly/cubes.gltf"))->id;
    Assets::AssetImportQueue queue(f.project.assetsPath(),f.project.cachePath());queue.enqueue(*f.assets.find(low));queue.waitIdle();auto results=queue.drainCompleted();
    REQUIRE(results.size()==1);REQUIRE(results[0].succeeded);REQUIRE(queue.commit(results[0],f.assets));
    auto context=Editor::captureModelCollisionContext(f.services,f.project,f.assets);
    Editor::ModelCollisionRequest independent;independent.entity=f.entity;independent.model=low;independent.submesh=0;
    independent.shape=Editor::ModelCollisionShape::ConvexHull;independent.sourceToCollider[3].x=1;
    const auto selected=Editor::previewModelCollision(context,independent);INFO(selected.message);REQUIRE(selected);
    CHECK(selected.inputTriangles==12);CHECK(selected.collider.offset==glm::vec3(3,1,-1));
    for(auto point:selected.collider.points){CHECK(point.x>=-1);CHECK(point.x<=1);}
    for(auto point:selected.geometry->vertices){CHECK(point.x>=2);CHECK(point.x<=4);}
    std::string error;CHECK_FALSE(Physics::convexHullGeometry({{0,0,0},{1,0,0},{0,1,0},{1,1,0}},error));
    std::vector<glm::vec3> sphere;for(int i=0;i<300;++i){const float y=1-2*(i+0.5F)/300;const float r=std::sqrt(1-y*y),a=i*2.39996323F;sphere.push_back({r*std::cos(a),y,r*std::sin(a)});}
    Physics::ConvexHullReport report;const auto hull=Physics::convexHullGeometry(sphere,error,{},&report);INFO(error);REQUIRE(hull);
    CHECK(hull->vertices.size()<=256);CHECK(report.vertexLimitReached);CHECK(report.outputVertices==hull->vertices.size());
    CHECK(report.maxError>0);CHECK(report.maxError<.05F);
}

TEST_CASE("IMP08 curved hulls obey vertex budgets report approximation and remain cookable", "[imp08][model-collision]")
{
    using namespace Arc;std::vector<glm::vec3> points;
    for(int i=0;i<1024;++i){const float y=1-2*(i+.5F)/1024,r=std::sqrt(1-y*y),a=i*2.39996323F;points.push_back({r*std::cos(a),y,r*std::sin(a)});}
    for(unsigned budget:{256u,32u,8u}) {
        CAPTURE(budget);Physics::ConvexHullReport report;std::string error;
        const auto hull=Physics::convexHullGeometry(points,error,{budget,1e-4F},&report);INFO(error);REQUIRE(hull);
        CHECK(hull->vertices.size()>=4);CHECK(hull->vertices.size()<=budget);CHECK(report.inputVertices==1024);
        CHECK(report.outputVertices==hull->vertices.size());CHECK(report.vertexLimitReached);CHECK(report.maxError>0);
        if(budget==256)CHECK(report.maxError<.05F);
        Scene::Scene scene;const auto entity=scene.createEntity("Simplified hull");
        auto& collider=scene.addComponent<Scene::Collider3DComponent>(entity);collider.shape=3;collider.points=hull->vertices;
        Physics::ScenePhysics physics(scene);REQUIRE(physics.start(error));
        CHECK(physics.raycast(Scene::PhysicsBackend::Jolt,{0,3,0},{0,-6,0}).size()==1);
        auto reversed=points;std::reverse(reversed.begin(),reversed.end());
        const auto again=Physics::convexHullGeometry(reversed,error,{budget,1e-4F});REQUIRE(again);
        CHECK(again->vertices==hull->vertices);CHECK(again->indices==hull->indices);
    }
    for(auto options:{Physics::ConvexHullOptions{3,1e-4F},{257,1e-4F},{256,0},{256,-1},{256,std::numeric_limits<float>::quiet_NaN()}}) {
        std::string error;CHECK_FALSE(Physics::convexHullGeometry(points,error,options));CHECK_FALSE(error.empty());
    }
}

TEST_CASE("IMP02 generated preview uses the mapped centre exactly once and IMP08 reports final counts", "[imp02][imp08][model-collision]")
{
    using namespace Arc;
    for(auto shape:{Editor::ModelCollisionShape::BoundingBox,Editor::ModelCollisionShape::ConvexHull,Editor::ModelCollisionShape::StaticMesh}) {
        ModelCollisionFixture f;auto& scene=f.services.editScene();auto& old=scene.addComponent<Scene::Collider3DComponent>(f.entity);old.offset={2,3,-1};
        const auto before=Scene::SceneSerializer::serialize(scene);
        Editor::ModelCollisionRequest request;request.entity=f.entity;request.shape=shape;request.hullOptions.maxVertices=6;
        const auto preview=Editor::previewModelCollision(Editor::captureModelCollisionContext(f.services,f.project,f.assets),request);
        INFO(preview.message);REQUIRE(preview);REQUIRE(preview.geometry);CHECK(preview.collider.offset==glm::vec3(4,1,-1));CHECK(preview.collider.rotation==glm::vec3(0));
        if(shape==Editor::ModelCollisionShape::ConvexHull) {
            CHECK(preview.hullReport.outputVertices==preview.collider.points.size());CHECK(preview.hullReport.outputVertices<=6);
            CHECK(preview.hullReport.vertexLimitReached);CHECK(preview.message.find("vertices")!=std::string::npos);
        }
        REQUIRE(f.apply(preview));std::string error;
        Physics::ScenePhysics physics(scene,Assets::collisionMeshProvider(f.project.assetsPath(),f.project.cachePath(),f.project.root(),f.assets));REQUIRE(physics.start(error));
        glm::vec3 expectedLow(std::numeric_limits<float>::max()),expectedHigh(-std::numeric_limits<float>::max()),actualLow=expectedLow,actualHigh=expectedHigh;
        for(auto p:preview.geometry->vertices){expectedLow=glm::min(expectedLow,p);expectedHigh=glm::max(expectedHigh,p);}
        const auto lines=physics.debugLines();REQUIRE_FALSE(lines.empty());
        for(const auto& line:lines)for(auto p:{line.from,line.to}){actualLow=glm::min(actualLow,p);actualHigh=glm::max(actualHigh,p);}
        CHECK(glm::length(actualLow-expectedLow)<.015F);CHECK(glm::length(actualHigh-expectedHigh)<.015F);
        REQUIRE(f.services.undo());CHECK(Scene::SceneSerializer::serialize(scene)==before);
        REQUIRE(f.services.redo());CHECK(scene.getComponent<Scene::Collider3DComponent>(f.entity).offset==glm::vec3(4,1,-1));
    }
}

TEST_CASE("IMP09 model collision regeneration resets local pose and restores it on undo", "[imp09][model-collision]")
{
    using namespace Arc;
    for(auto shape:{Editor::ModelCollisionShape::BoundingBox,Editor::ModelCollisionShape::ConvexHull,Editor::ModelCollisionShape::StaticMesh}) {
        ModelCollisionFixture f;auto& scene=f.services.editScene();
        auto& transform=scene.getComponent<Scene::TransformComponent>(f.entity);transform.translation={4,2,-1};transform.scale={1.5F,1.5F,1.5F};transform.rotation=glm::angleAxis(.4F,glm::vec3(0,1,0));
        auto& old=scene.addComponent<Scene::Collider3DComponent>(f.entity);old.offset={2,3,-1};old.rotation={20,35,65};
        const auto before=Scene::SceneSerializer::serialize(scene);const auto preview=f.preview(shape);INFO(preview.message);REQUIRE(preview);REQUIRE(preview.geometry);
        CHECK(preview.collider.offset==glm::vec3(4,1,-1));CHECK(preview.collider.rotation==glm::vec3(0));
        REQUIRE(f.apply(preview));std::string error;std::vector<glm::vec3> raw;
        if(shape==Editor::ModelCollisionShape::StaticMesh) {
            const auto resource=Assets::loadCollisionMesh(f.project.assetsPath()/preview.resourceRelativePath,error);REQUIRE(resource);raw=resource->vertices;
        } else raw=preview.collider.points;
        REQUIRE(raw.size()==preview.geometry->vertices.size());
        const auto q=Scene::colliderLocalRotation(preview.collider);
        for(std::size_t i=0;i<raw.size();++i)CHECK(glm::length(preview.geometry->vertices[i]-(preview.collider.offset+q*raw[i]))<1e-5F);
        Physics::ScenePhysics physics(scene,Assets::collisionMeshProvider(f.project.assetsPath(),f.project.cachePath(),f.project.root(),f.assets));REQUIRE(physics.start(error));
        const auto world=scene.worldTransform(f.entity);
        glm::vec3 expectedLow(std::numeric_limits<float>::max()),expectedHigh(-std::numeric_limits<float>::max()),actualLow=expectedLow,actualHigh=expectedHigh;
        for(auto p:preview.geometry->vertices){const auto v=glm::vec3(world*glm::vec4(p,1));expectedLow=glm::min(expectedLow,v);expectedHigh=glm::max(expectedHigh,v);}
        const auto lines=physics.debugLines();REQUIRE_FALSE(lines.empty());
        for(const auto& line:lines)for(auto p:{line.from,line.to}){actualLow=glm::min(actualLow,p);actualHigh=glm::max(actualHigh,p);}
        CHECK(glm::length(actualLow-expectedLow)<.02F);CHECK(glm::length(actualHigh-expectedHigh)<.02F);
        REQUIRE(f.services.undo());CHECK(Scene::SceneSerializer::serialize(scene)==before);REQUIRE(f.services.redo());
        CHECK(scene.getComponent<Scene::Collider3DComponent>(f.entity).rotation==glm::vec3(0));
    }
}

TEST_CASE("Generated triangle collision resources survive undo reimport relocation Prefab and project isolation", "[model-collision]")
{
    using namespace Arc;ModelCollisionFixture f;const auto preview=f.preview(Editor::ModelCollisionShape::StaticMesh,0);INFO(preview.message);REQUIRE(preview);
    REQUIRE(f.apply(preview));const auto id=preview.collider.meshAsset;REQUIRE(f.assets.isValidReference(id,Assets::AssetType::CollisionMesh));
    const auto record=*f.assets.find(id);CHECK(record.importer=="CollisionMeshImporter");CHECK(std::filesystem::exists(f.project.assetsPath()/record.relativePath));
    REQUIRE(f.services.undo());CHECK_FALSE(f.services.editScene().hasComponent<Scene::Collider3DComponent>(f.entity));CHECK(std::filesystem::exists(f.project.assetsPath()/record.relativePath));
    REQUIRE(f.services.redo());
    std::string error;const auto source=Scene::SceneSerializer::serialize(f.services.editScene());auto loaded=Scene::SceneSerializer::deserialize(source);REQUIRE(loaded);
    CHECK(loaded.scene->getComponent<Scene::Collider3DComponent>(f.entity).meshAsset==id);
    auto prefab=Scene::Prefab::capture(f.services.editScene(),f.entity,error);REQUIRE(prefab);
    const auto path=f.project.assetsPath()/"Generated.arcprefab";REQUIRE(Scene::PrefabSerializer::save(*prefab,path,error));
    auto prefabLoaded=Scene::PrefabSerializer::load(path,error);REQUIRE(prefabLoaded);
    auto provider=Assets::collisionMeshProvider(f.project.assetsPath(),f.project.cachePath(),f.project.root(),f.assets);
    const auto geometry=provider(id,error);INFO(error);REQUIRE(geometry);CHECK(geometry->indices.size()==36);CHECK(provider(id,error)==geometry);
    Assets::AssetRegistry empty;CHECK_FALSE(Assets::collisionMeshProvider(f.project.assetsPath(),f.project.cachePath(),f.project.root(),empty)(id,error));
    Assets::AssetImportQueue queue(f.project.assetsPath(),f.project.cachePath());queue.enqueue(*f.assets.find(f.model));queue.waitIdle();
    auto results=queue.drainCompleted();REQUIRE(results.size()==1);REQUIRE(results[0].succeeded);REQUIRE(queue.commit(results[0],f.assets));
    REQUIRE(Assets::AssetFileOperations(f.project.assetsPath(),f.assets).move(f.model,"Moved/cubes.gltf"));
    CHECK(Assets::collisionMeshProvider(f.project.assetsPath(),f.project.cachePath(),f.project.root(),f.assets)(id,error));
    Assets::AssetImportTracker tracker;const auto pending=tracker.pendingImports(f.project.assetsPath(),f.assets);CHECK(std::ranges::find(pending,id)!=pending.end());
    queue.enqueue(*f.assets.find(id));queue.waitIdle();auto imported=queue.drainCompleted();REQUIRE(imported.size()==1);REQUIRE(imported[0].succeeded);REQUIRE(queue.commit(imported[0],f.assets));
    REQUIRE(f.services.undo());REQUIRE(Assets::AssetFileOperations(f.project.assetsPath(),f.assets).move(id,"Moved/Baked.ARCCOLLISION"));
    REQUIRE(f.services.redo());CHECK(Assets::collisionMeshProvider(f.project.assetsPath(),f.project.cachePath(),f.project.root(),f.assets)(id,error));
    REQUIRE(f.assets.unregisterAsset(f.model));CHECK(Assets::collisionMeshProvider(f.project.assetsPath(),f.project.cachePath(),f.project.root(),f.assets)(id,error));
}

TEST_CASE("Generated collisions match scaled hierarchy world bounds without rewriting local transforms", "[model-collision][model-collision-review]")
{
    using namespace Arc;
    for(auto shape:{Editor::ModelCollisionShape::BoundingBox,Editor::ModelCollisionShape::ConvexHull,Editor::ModelCollisionShape::StaticMesh}) {
        ModelCollisionFixture f;auto& scene=f.services.editScene();const auto parent=scene.createEntity("Scaled model parent");
        scene.getComponent<Scene::TransformComponent>(parent).translation={12,3,-4};scene.getComponent<Scene::TransformComponent>(parent).scale={2,2,2};
        scene.getComponent<Scene::TransformComponent>(parent).setRotation2D(.4F);REQUIRE(scene.setParent(f.entity,parent));
        scene.getComponent<Scene::TransformComponent>(f.entity).translation={1,2,1};scene.getComponent<Scene::TransformComponent>(f.entity).scale={1.5F,1.5F,1.5F};
        const auto original=scene.getComponent<Scene::TransformComponent>(f.entity);const auto world=scene.worldTransform(f.entity);
        const auto preview=f.preview(shape);INFO(preview.message);REQUIRE(preview);REQUIRE(preview.geometry);
        glm::vec3 expectedMin(std::numeric_limits<float>::max()),expectedMax(-std::numeric_limits<float>::max());
        for(auto p:preview.geometry->vertices){const auto v=glm::vec3(world*glm::vec4(p,1));expectedMin=glm::min(expectedMin,v);expectedMax=glm::max(expectedMax,v);}
        REQUIRE(f.apply(preview));std::string error;
        Physics::ScenePhysics physics(scene,Assets::collisionMeshProvider(f.project.assetsPath(),f.project.cachePath(),f.project.root(),f.assets));REQUIRE(physics.start(error));
        CHECK(physics.bodyCount(Scene::PhysicsBackend::Jolt)==1);const auto lines=physics.debugLines();REQUIRE_FALSE(lines.empty());
        glm::vec3 actualMin(std::numeric_limits<float>::max()),actualMax(-std::numeric_limits<float>::max());
        for(const auto& line:lines)for(auto p:{line.from,line.to}){actualMin=glm::min(actualMin,p);actualMax=glm::max(actualMax,p);}
        CHECK(glm::length(actualMin-expectedMin)<.001F);CHECK(glm::length(actualMax-expectedMax)<.001F);
        const auto after=scene.getComponent<Scene::TransformComponent>(f.entity);CHECK(after.translation==original.translation);CHECK(after.scale==original.scale);CHECK(after.parent==original.parent);
    }
}

TEST_CASE("Collision generation rejects stale scene source metadata project and unsupported bodies atomically", "[model-collision]")
{
    using namespace Arc;ModelCollisionFixture f;auto preview=f.preview(Editor::ModelCollisionShape::StaticMesh);REQUIRE(preview);
    SECTION("scene changed"){f.services.editScene().getComponent<Scene::TransformComponent>(f.entity).translation.x=2;CHECK_FALSE(f.apply(preview));}
    SECTION("source changed"){std::ofstream(f.project.assetsPath()/"cubes.bin",std::ios::binary|std::ios::app)<<"changed";CHECK_FALSE(f.apply(preview));}
    SECTION("metadata changed"){std::ofstream(f.project.assetsPath()/"cubes.gltf.meta",std::ios::app)<<" ";CHECK_FALSE(f.apply(preview));}
    SECTION("different session"){Project::ProjectContext another(f.project.definition(),f.project.projectFile());CHECK_FALSE(f.services.executeCommand(std::make_unique<Editor::GenerateModelCollisionCommand>(another,f.assets,preview)));}
    SECTION("dynamic"){f.services.editScene().addComponent<Scene::RigidBody3DComponent>(f.entity).bodyType=2;CHECK_FALSE(f.preview(Editor::ModelCollisionShape::StaticMesh));}
    SECTION("parented static preview"){const auto parent=f.services.editScene().createEntity("Parent");REQUIRE(f.services.editScene().setParent(f.entity,parent));REQUIRE(f.preview(Editor::ModelCollisionShape::StaticMesh));}
    SECTION("dynamic ancestor"){const auto parent=f.services.editScene().createEntity("Dynamic parent");f.services.editScene().addComponent<Scene::RigidBody3DComponent>(parent).bodyType=2;REQUIRE(f.services.editScene().setParent(f.entity,parent));CHECK_FALSE(f.preview(Editor::ModelCollisionShape::StaticMesh));}
    SECTION("path obstruction"){
        {std::ofstream(f.project.assetsPath()/"Collisions")<<"keep this file";}
        CHECK_FALSE(f.apply(preview));CHECK(std::filesystem::is_regular_file(f.project.assetsPath()/"Collisions"));
    }
    SECTION("existing collision file"){
        const auto target=f.project.assetsPath()/preview.resourceRelativePath;std::filesystem::create_directories(target.parent_path());
        {std::ofstream(target)<<"original file";}
        const auto hash=Assets::AssetCache::hashFile(target);CHECK_FALSE(f.apply(preview));CHECK(Assets::AssetCache::hashFile(target)==hash);
    }
    SECTION("missing submesh"){Editor::ModelCollisionRequest request;request.entity=f.entity;request.submesh=99;CHECK_FALSE(Editor::previewModelCollision(Editor::captureModelCollisionContext(f.services,f.project,f.assets),request));}
    SECTION("Play mode"){REQUIRE(f.services.enterPlayMode());CHECK_FALSE(f.apply(preview));CHECK_FALSE(f.preview(Editor::ModelCollisionShape::BoundingBox));REQUIRE(f.services.stopPlayMode());}
    SECTION("singular mapping"){Editor::ModelCollisionRequest request;request.entity=f.entity;request.sourceToCollider[0][0]=0;CHECK_FALSE(Editor::previewModelCollision(Editor::captureModelCollisionContext(f.services,f.project,f.assets),request));}
    CHECK_FALSE(f.services.editScene().hasComponent<Scene::Collider3DComponent>(f.entity));CHECK(f.services.commandHistory().undoCount()==0);
}

TEST_CASE("Generated collision meshes validate versions corruption redo and actual Jolt queries", "[model-collision]")
{
    using namespace Arc;ModelCollisionFixture f;auto preview=f.preview(Editor::ModelCollisionShape::StaticMesh,0);REQUIRE(preview);REQUIRE(f.apply(preview));
    const auto id=preview.collider.meshAsset;const auto path=f.project.assetsPath()/f.assets.find(id)->relativePath;
    std::string error;Physics::ScenePhysics physics(f.services.editScene(),Assets::collisionMeshProvider(f.project.assetsPath(),f.project.cachePath(),f.project.root(),f.assets));
    REQUIRE(physics.start(error));const auto hits=physics.raycast(Scene::PhysicsBackend::Jolt,{2,5,-1},{0,-10,0});REQUIRE_FALSE(hits.empty());CHECK(hits.front().entity==f.entity.id);physics.stop();
    REQUIRE(f.services.undo());
    SECTION("future geometry version"){{std::ofstream(path)<<R"({"formatVersion":99})";}CHECK_FALSE(Assets::loadCollisionMesh(path,error));}
    SECTION("metadata importer changed") {
        const auto sidecar=Assets::AssetMetadataSerializer::metaPathFor(path);auto metadata=Assets::AssetMetadataSerializer::load(sidecar);REQUIRE(metadata);
        metadata.metadata->importer="UnknownCollisionImporter";REQUIRE(Assets::AssetMetadataSerializer::saveAtomic(*metadata.metadata,sidecar,&error));
    }
    SECTION("unsupported registered importer version") {
        const auto sidecar=Assets::AssetMetadataSerializer::metaPathFor(path);auto metadata=Assets::AssetMetadataSerializer::load(sidecar);REQUIRE(metadata);
        metadata.metadata->importerVersion=2;REQUIRE(Assets::AssetMetadataSerializer::saveAtomic(*metadata.metadata,sidecar,&error));REQUIRE(f.assets.updateMetadata(*metadata.metadata));
        CHECK_FALSE(Assets::collisionMeshProvider(f.project.assetsPath(),f.project.cachePath(),f.project.root(),f.assets)(id,error));
    }
    CHECK_FALSE(f.services.redo());CHECK_FALSE(f.services.editScene().hasComponent<Scene::Collider3DComponent>(f.entity));
    CHECK(Physics::PhysicsWorld3D::activeResources().worlds==0);
}

TEST_CASE("Measure model collision generation and runtime on three independent fixtures", "[.model-collision-metrics]")
{
    using namespace Arc;const char* output=std::getenv("ARC_MODEL_COLLISION_METRICS_FILE");
    if(!output){SUCCEED("Explicit measurement not requested");return;}
    nlohmann::json measurements=nlohmann::json::array();
    const auto elapsed=[](auto start){return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();};
    const auto percentile=[](std::vector<double> values){std::ranges::sort(values);return values[static_cast<std::size_t>(std::ceil(values.size()*0.95))-1];};
    for(int round=0;round<3;++round)for(auto shape:{Editor::ModelCollisionShape::BoundingBox,Editor::ModelCollisionShape::ConvexHull,Editor::ModelCollisionShape::StaticMesh}) {
        ModelCollisionFixture f;std::vector<double> generation,cook,steps;Editor::ModelCollisionPreview preview;
        for(int sample=0;sample<10;++sample){preview=f.preview(shape);INFO(preview.message);REQUIRE(preview);generation.push_back(preview.generationMilliseconds);cook.push_back(preview.preflightMilliseconds);}
        const auto applyBegin=std::chrono::steady_clock::now();REQUIRE(f.apply(preview));const auto applyMs=elapsed(applyBegin);auto& scene=f.services.editScene();const auto ball=scene.createEntity("Measured sphere");
        scene.getComponent<Scene::TransformComponent>(ball).translation={2,5,-1};scene.addComponent<Scene::RigidBody3DComponent>(ball);
        auto& collider=scene.addComponent<Scene::Collider3DComponent>(ball);collider.shape=1;collider.radius=0.25F;
        std::string error;double startMs=0;float height=0;
        {
            Physics::ScenePhysics physics(scene,Assets::collisionMeshProvider(f.project.assetsPath(),f.project.cachePath(),f.project.root(),f.assets));
            const auto begin=std::chrono::steady_clock::now();REQUIRE(physics.start(error));startMs=elapsed(begin);
            for(int tick=0;tick<120;++tick){const auto step=std::chrono::steady_clock::now();REQUIRE(physics.step(1.0/60,error));steps.push_back(elapsed(step));}
            height=scene.getComponent<Scene::TransformComponent>(ball).translation.y;CHECK(height>2.1F);CHECK(height<2.4F);physics.stop();
        }
        const auto resources=Physics::PhysicsWorld3D::activeResources();CHECK(resources.worlds==0);CHECK(resources.workers==0);
        measurements.push_back({{"round",round},{"shape",static_cast<int>(shape)},{"generationMs",generation},{"cookMs",cook},
            {"generationP95Ms",percentile(generation)},{"cookP95Ms",percentile(cook)},{"applyMs",applyMs},{"worldStartMs",startMs},
            {"stepMs",steps},{"stepP95Ms",percentile(steps)},{"landingHeight",height},{"worldsAfter",resources.worlds},{"workersAfter",resources.workers}});
    }
    std::ofstream file(std::filesystem::path(output),std::ios::binary);REQUIRE(file.good());
    file<<nlohmann::json{{"fixture","two offset cubes, 16 selected vertices, 24 triangles, one falling sphere"},
        {"rounds",3},{"previewsPerShapePerRound",10},{"stepsPerWorld",120},{"measurements",measurements}}.dump(2);
}

namespace
{
using namespace Arc;
const auto fixtures=std::filesystem::path(ARC_TEST_SOURCE_DIR)/"tests/models/contract-v1";
Assets::AssetMetadata modelMetadata()
{
    Assets::AssetMetadata m;m.id=Core::Uuid::generate();m.type=Assets::AssetType::Model;m.importer="ModelImporter";m.importerVersion=1;return m;
}
struct ModelFixture
{
    std::filesystem::path root=std::filesystem::temp_directory_path()/("arc-model-"+Core::Uuid::generate().toString());
    std::filesystem::path assets=root/"Assets",cache=root/"Cache";
    Assets::AssetRegistry registry;
    Assets::AssetMetadata metadata=modelMetadata();
    ModelFixture(){std::filesystem::create_directories(assets);std::filesystem::create_directories(cache);
        for(const auto* name:{"external.gltf","triangle.bin","checker.png"})std::filesystem::copy_file(fixtures/name,assets/name);
        REQUIRE(Assets::AssetMetadataSerializer::saveAtomic(metadata,Assets::AssetMetadataSerializer::metaPathFor(assets/"external.gltf")));
        Assets::AssetScanner scanner(assets,registry);REQUIRE(scanner.scan().succeeded());
    }
    // All test fixtures are retained; no directory or cache cleanup.
};
class CountingModelImporter final : public Assets::AssetImporter
{
public:
    explicit CountingModelImporter(std::atomic<unsigned>& count):count_(count){}
    std::string_view name() const noexcept override{return "ModelImporter";}
    std::uint32_t version() const noexcept override{return Assets::ModelContractVersion;}
    Assets::AssetType assetType() const noexcept override{return Assets::AssetType::Model;}
    Assets::AssetImporterResult import(const Assets::AssetImportContext& context) const override {
        ++count_;
        return defaults_.find(name(),version(),assetType())->import(context);
    }
private:
    std::atomic<unsigned>& count_;
    Assets::AssetImporterRegistry defaults_=Assets::AssetImporterRegistry::createDefaults();
};
}

TEST_CASE("External rigged model reports the supported skeletal contract", "[model-real-input]")
{
    const char* input=std::getenv("ARC_REAL_RIGGED_MODEL");
    if(!input){SUCCEED("External input not requested");return;}
    const auto source=std::filesystem::path(input);std::string error;
    auto model=Assets::importModel(source,source.parent_path(),modelMetadata(),error);
    INFO(error);REQUIRE(model);REQUIRE_FALSE(model->skeletons.empty());
    for(const auto& binding:model->skinnedMeshes){
        const auto skeleton=std::ranges::find(model->skeletons,binding.skeleton,&Arc::Animation::Skeleton::id);
        REQUIRE(skeleton!=model->skeletons.end());Arc::Animation::SkinningPalette palette;
        INFO(binding.id.toString());REQUIRE(Arc::Animation::skinningPalette(*skeleton,binding,Arc::Animation::referencePose(*skeleton),palette,error));
    }
    REQUIRE(Assets::modelPrefab(*model,error));
    std::cout<<"Read-only rigged import passed: nodes="<<model->nodes.size()<<" skeletons="<<model->skeletons.size()<<" bindings="<<model->skinnedMeshes.size()<<" joints="<<model->skeletons[0].joints.size()<<"\n";
}

TEST_CASE("Model image import accepts 1024 MiB and reports actual RGBA8 overage", "[model][model-image-budget]")
{
    ModelFixture fixture;
    const auto modelPath = fixture.assets / "external.gltf";
    const auto imagePath = fixture.assets / "checker.png";
    const auto read = [&](const auto& path) {
        std::ifstream stream(path, std::ios::binary);
        REQUIRE(stream.good());
        return std::string(std::istreambuf_iterator<char>(stream), {});
    };
    auto image = read(imagePath);
    REQUIRE(image.size() > 24);
    auto model = nlohmann::json::parse(read(modelPath));
    const auto setDimensions = [&](std::uint32_t width, std::uint32_t height) {
        for (int byte = 0; byte < 4; ++byte) {
            image[16 + byte] = static_cast<char>(width >> (24 - 8 * byte));
            image[20 + byte] = static_cast<char>(height >> (24 - 8 * byte));
        }
        // Only the header is used at import. Exercise the budget without
        // allocating or writing gigabytes of decoded pixels.
        std::ofstream(imagePath, std::ios::binary) << image;
    };
    std::string error;
    SECTION("exact aggregate limit and the next image")
    {
        setDimensions(8192, 8192);
        for (int i = 1; i < 4; ++i)
            model["images"].push_back({{"name", "Budget image " + std::to_string(i)}, {"uri", "checker.png"}});
        std::ofstream(modelPath) << model.dump();
        const auto accepted = Arc::Assets::importModel(modelPath, fixture.assets, fixture.metadata, error);
        INFO(error);
        REQUIRE(accepted);
        CHECK(accepted->images.size() == 4);
        model["images"].push_back({{"name", "Over budget"}, {"uri", "checker.png"}});
        std::ofstream(modelPath) << model.dump();
        CHECK_FALSE(Arc::Assets::importModel(modelPath, fixture.assets, fixture.metadata, error));
        CHECK(error.find("8192x8192, 67108864 pixels, 256.00 MiB") != std::string::npos);
        CHECK(error.find("model total 335544320 pixels, 1280.00 MiB (1342.18 MB)") != std::string::npos);
        CHECK(error.find("limit 1024 MiB; over 67108864 pixels (256.000000 MiB)") != std::string::npos);
    }
    SECTION("individual dimensions still have a limit")
    {
        setDimensions(8193, 4096);
        CHECK_FALSE(Arc::Assets::importModel(modelPath, fixture.assets, fixture.metadata, error));
        CHECK(error.find("8193x4096, 33558528 pixels") != std::string::npos);
        CHECK(error.find("width and height must be 1..8192 pixels") != std::string::npos);
    }
}

TEST_CASE("Model cache hits bypass source conversion and unrelated deletion does not enqueue models", "[model-loading]")
{
    ModelFixture f;
    {std::ofstream script(f.assets/"unrelated.lua");script<<"return {}";}
    REQUIRE(Assets::AssetScanner(f.assets,f.registry).scan().succeeded());
    Assets::AssetImportTracker tracker;
    CHECK(tracker.pendingImports(f.assets,f.registry).size()==3);
    std::atomic<unsigned> imports=0;Assets::AssetImporterRegistry importers;
    REQUIRE(importers.registerImporter(std::make_unique<CountingModelImporter>(imports)));
    std::atomic<unsigned> preparedImages=0;std::atomic<bool> preparationOnWorker=true;
    const auto caller=std::this_thread::get_id();
    Assets::AssetImportQueue queue(f.assets,f.cache,std::move(importers),{},[&](const Assets::ModelAsset& model){
        ++preparedImages;
        if(std::this_thread::get_id()==caller)preparationOnWorker=false;
        auto result=std::make_shared<Assets::PreparedModelImages>();result->model=model.id;result->sourceIdentity=&model;
        return result;
    });
    const auto run=[&]{queue.enqueue(*f.registry.find(f.metadata.id));queue.waitIdle();auto results=queue.drainCompleted();REQUIRE(results.size()==1);return std::move(results[0]);};
    auto first=run();REQUIRE(first.succeeded);REQUIRE(queue.commit(first,f.registry));
    tracker.acknowledge(f.assets,*f.registry.find(f.metadata.id));
    CHECK(imports==1);
    // Import other source assets once, just as project startup does.
    auto defaults=Assets::AssetImporterRegistry::createDefaults();
    Assets::AssetCache cache(f.cache);
    Assets::AssetImportService service(f.assets,f.registry,defaults,cache);
    for(auto id:f.registry.assetIds())if(id!=f.metadata.id) {
        REQUIRE(service.import(id).succeeded);tracker.acknowledge(f.assets,*f.registry.find(id));
    }
    CHECK(tracker.pendingImports(f.assets,f.registry).empty());
    auto hit=run();REQUIRE(hit.succeeded);CHECK(hit.cacheHit);REQUIRE(hit.modelAsset);CHECK(imports==1);
    std::string placementError;CHECK(hit.modelPlacementPrepared);REQUIRE(hit.modelPlacement);CHECK(hit.modelPlacement->validate(placementError));
    CHECK(preparationOnWorker);CHECK(preparedImages==2);REQUIRE(hit.modelImages);
    CHECK(hit.modelImages->sourceIdentity==hit.modelAsset.get());CHECK(hit.modelImages->model==hit.id);
    REQUIRE(queue.commit(hit,f.registry));
    const auto cachePath=f.registry.find(f.metadata.id)->cachePath;
    const auto* script=f.registry.find(std::filesystem::path("unrelated.lua"));REQUIRE(script);
    Assets::AssetFileOperations files(f.assets,f.registry);REQUIRE(files.remove(script->id));
    REQUIRE(Assets::AssetScanner(f.assets,f.registry).scan().succeeded());
    CHECK(tracker.pendingImports(f.assets,f.registry).empty());
    CHECK(f.registry.find(f.metadata.id)->status==Assets::AssetImportStatus::Ready);
    CHECK(f.registry.find(f.metadata.id)->cachePath==cachePath);CHECK(imports==1);
    // A raw .bin edit must still invalidate its owning model, even without a sidecar.
    {std::fstream buffer(f.assets/"triangle.bin",std::ios::binary|std::ios::in|std::ios::out);float x=.3F;buffer.write(reinterpret_cast<const char*>(&x),4);}
    auto time=std::filesystem::last_write_time(f.assets/"triangle.bin");
    std::filesystem::last_write_time(f.assets/"triangle.bin",time+std::chrono::seconds(2));
    const auto pending=tracker.pendingImports(f.assets,f.registry);REQUIRE(pending.size()==1);CHECK(pending[0]==f.metadata.id);
    auto changed=run();REQUIRE(changed.succeeded);CHECK_FALSE(changed.cacheHit);CHECK(imports==2);REQUIRE(queue.commit(changed,f.registry));
    tracker.acknowledge(f.assets,*f.registry.find(f.metadata.id));CHECK(tracker.pendingImports(f.assets,f.registry).empty());
    // Synchronous imports share the same cache-before-conversion path.
    Assets::AssetImporterRegistry syncImporters;REQUIRE(syncImporters.registerImporter(std::make_unique<CountingModelImporter>(imports)));
    Assets::AssetImportService sync(f.assets,f.registry,syncImporters,cache);
    auto syncHit=sync.import(f.metadata.id);REQUIRE(syncHit.succeeded);CHECK(syncHit.cacheHit);CHECK(imports==2);
}

TEST_CASE("Cached model preserves existing fingerprint settings and cache identity", "[model-loading]")
{
    using Setting=decltype(Assets::AssetMetadata{}.importSettings)::mapped_type;
    for(const Setting& value:{Setting{std::int64_t{42}},Setting{std::string{"original"}},Setting{true}}) {
        ModelFixture f;
        f.metadata.importSettings["model.inputs"]=value;
        REQUIRE(Assets::AssetMetadataSerializer::saveAtomic(f.metadata,
            Assets::AssetMetadataSerializer::metaPathFor(f.assets/"external.gltf")));
        REQUIRE(Assets::AssetScanner(f.assets,f.registry).scan().succeeded());
        auto importers=Assets::AssetImporterRegistry::createDefaults();
        Assets::AssetCache cache(f.cache);
        Assets::AssetImportService service(f.assets,f.registry,importers,cache);
        REQUIRE(service.import(f.metadata.id).succeeded);
        const auto* record=f.registry.find(f.metadata.id);REQUIRE(record);
        const auto settings=record->importSettings;
        const auto contentHash=record->contentHash;
        const auto cachePath=record->cachePath;
        REQUIRE(settings.at("model.inputs")==value);
        std::string error;
        auto cached=Assets::loadCurrentModel(f.assets,f.cache,*record,error);
        REQUIRE(cached);
        CHECK(cached->settings==settings);
        CHECK(record->importSettings==settings);
        CHECK(record->contentHash==contentHash);
        CHECK(record->cachePath==cachePath);
    }
}

TEST_CASE("Model image preparation failure preserves committed cached artifact", "[model-loading]")
{
    ModelFixture f;Assets::AssetCache cache(f.cache);
    auto importers=Assets::AssetImporterRegistry::createDefaults();
    Assets::AssetImportService service(f.assets,f.registry,importers,cache);
    REQUIRE(service.import(f.metadata.id).succeeded);
    const auto previousHash=f.registry.find(f.metadata.id)->contentHash;
    const auto previousCache=f.registry.find(f.metadata.id)->cachePath;
    Assets::AssetImportQueue queue(f.assets,f.cache,{},[](const Assets::ModelAsset&)->std::shared_ptr<const Assets::PreparedModelImages>{
        throw std::runtime_error("injected image preparation failure");
    });
    queue.enqueue(*f.registry.find(f.metadata.id));queue.waitIdle();auto results=queue.drainCompleted();
    REQUIRE(results.size()==1);CHECK_FALSE(results[0].succeeded);REQUIRE(queue.commit(results[0],f.registry));
    CHECK(f.registry.find(f.metadata.id)->contentHash==previousHash);
    CHECK(f.registry.find(f.metadata.id)->cachePath==previousCache);CHECK(cache.contains(previousCache));
}

TEST_CASE("Model edits during image preparation reject stale publication", "[model-loading]")
{
    ModelFixture f;Assets::AssetCache cache(f.cache);
    auto importers=Assets::AssetImporterRegistry::createDefaults();
    Assets::AssetImportService service(f.assets,f.registry,importers,cache);
    REQUIRE(service.import(f.metadata.id).succeeded);
    const auto previousHash=f.registry.find(f.metadata.id)->contentHash;
    const auto previousCache=f.registry.find(f.metadata.id)->cachePath;
    Assets::AssetImportQueue queue(f.assets,f.cache,{},[&](const Assets::ModelAsset& model){
        std::ofstream changed(f.assets/"triangle.bin",std::ios::binary|std::ios::app);changed.put('x');changed.close();
        auto pixels=std::make_shared<Assets::PreparedModelImages>();pixels->model=model.id;pixels->sourceIdentity=&model;
        return pixels;
    });
    queue.enqueue(*f.registry.find(f.metadata.id));queue.waitIdle();auto results=queue.drainCompleted();
    REQUIRE(results.size()==1);REQUIRE(results[0].succeeded);CHECK(results[0].cacheHit);
    CHECK_FALSE(queue.commit(results[0],f.registry));
    CHECK(f.registry.find(f.metadata.id)->contentHash==previousHash);
    CHECK(f.registry.find(f.metadata.id)->cachePath==previousCache);CHECK(cache.contains(previousCache));
}

TEST_CASE("Profile small model cache and placement CPU phases", "[.model-cpu-profile]")
{
    // Diagnostic only: phase timings never substitute for editor budget runs.
    long long coldUuid=0,warmUuid=0;bool idsValid=false;
    std::thread uuidProbe([&] {
        const auto start=std::chrono::steady_clock::now();
        const auto first=Core::Uuid::generate();
        const auto generated=std::chrono::steady_clock::now();
        const auto second=Core::Uuid::generate();
        const auto ended=std::chrono::steady_clock::now();
        coldUuid=std::chrono::duration_cast<std::chrono::microseconds>(generated-start).count();
        warmUuid=std::chrono::duration_cast<std::chrono::microseconds>(ended-generated).count();
        idsValid=first.isValid()&&second.isValid()&&first!=second;
    });uuidProbe.join();REQUIRE(idsValid);
    std::cout<<"UUID fresh-thread first-us="<<coldUuid<<" next-us="<<warmUuid<<'\n';
    ModelFixture f;
    Assets::AssetCache cache(f.cache);
    const auto importers=Assets::AssetImporterRegistry::createDefaults();
    Assets::AssetImportService service(f.assets,f.registry,importers,cache);
    REQUIRE(service.import(f.metadata.id).succeeded);
    const auto* record=f.registry.find(f.metadata.id);REQUIRE(record);
    std::string error;
    std::vector<long long> loadTimes,currentTimes,placementTimes;
    for(unsigned iteration=0;iteration<20;++iteration) {
        const auto start=std::chrono::steady_clock::now();
        auto model=Assets::loadModel(f.cache/record->cachePath,error);
        const auto loaded=std::chrono::steady_clock::now();
        REQUIRE(model);
        auto current=Assets::loadCurrentModel(f.assets,f.cache,*record,error);
        const auto checked=std::chrono::steady_clock::now();
        REQUIRE(current);
        auto placement=Assets::modelPrefab(*model,error);
        const auto prepared=std::chrono::steady_clock::now();
        REQUIRE(placement);
        loadTimes.push_back(std::chrono::duration_cast<std::chrono::microseconds>(loaded-start).count());
        currentTimes.push_back(std::chrono::duration_cast<std::chrono::microseconds>(checked-loaded).count());
        placementTimes.push_back(std::chrono::duration_cast<std::chrono::microseconds>(prepared-checked).count());
    }
    const auto report=[](const char* name,auto times){std::sort(times.begin(),times.end());
        std::cout<<name<<" us min="<<times.front()<<" median="<<times[times.size()/2]<<" max="<<times.back()<<'\n';};
    report("cache-decode",loadTimes);report("cache-input-validation",currentTimes);report("placement",placementTimes);
}

TEST_CASE("Dense model uses one conversion and publishes a prepared cached model", "[model-loading]")
{
    ModelFixture f;
    constexpr unsigned vertices=120000; // 40,000 triangles, retained on D: for inspection.
    {
        std::ofstream buffer(f.assets/"dense.bin",std::ios::binary);
        const float triangle[]={0,0,0,1,0,0,0,1,0};
        for(unsigned i=0;i<vertices/3;++i)buffer.write(reinterpret_cast<const char*>(triangle),sizeof(triangle));
    }
    nlohmann::json source={{"asset",{{"version","2.0"}}},{"buffers",{{{"uri","dense.bin"},{"byteLength",vertices*12}}}},
        {"bufferViews",{{{"buffer",0},{"byteLength",vertices*12}}}},
        {"accessors",{{{"bufferView",0},{"componentType",5126},{"count",vertices},{"type","VEC3"},{"min",{0,0,0}},{"max",{1,1,0}}}}},
        {"meshes",{{{"name","Dense"},{"primitives",{{{"attributes",{{"POSITION",0}}}}}}}}},
        {"nodes",{{{"mesh",0}}}},{"scenes",{{{"nodes",{0}}}}},{"scene",0}};
    {std::ofstream file(f.assets/"external.gltf");file<<source.dump();}
    std::atomic<unsigned> imports=0;Assets::AssetImporterRegistry importers;
    REQUIRE(importers.registerImporter(std::make_unique<CountingModelImporter>(imports)));
    Assets::AssetImportQueue queue(f.assets,f.cache,std::move(importers));
    const auto run=[&]{queue.enqueue(*f.registry.find(f.metadata.id));queue.waitIdle();auto results=queue.drainCompleted();REQUIRE(results.size()==1);return std::move(results[0]);};
    const auto start=std::chrono::steady_clock::now();auto first=run();REQUIRE(first.succeeded);REQUIRE(first.modelAsset);
    CHECK(first.modelAsset->meshes[0].vertices.size()==vertices);CHECK(first.modelAsset->meshes[0].indices.size()==vertices);
    const auto imported=std::chrono::steady_clock::now();REQUIRE(queue.commit(first,f.registry));
    const auto committed=std::chrono::steady_clock::now();auto hit=run();REQUIRE(hit.succeeded);CHECK(hit.cacheHit);REQUIRE(hit.modelAsset);CHECK(imports==1);
    CHECK(hit.modelAsset->meshes[0].vertices.size()==vertices);REQUIRE(queue.commit(hit,f.registry));
    std::cout<<"Dense model 40000 triangles: import="<<std::chrono::duration_cast<std::chrono::milliseconds>(imported-start).count()
        <<"ms, UI commit="<<std::chrono::duration_cast<std::chrono::microseconds>(committed-imported).count()
        <<"us, cached worker="<<std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-committed).count()<<"ms\n";
}
TEST_CASE("Model parser enforces fixtures converts geometry and persists subresource identity", "[model][assets]")
{
    auto metadata=modelMetadata();std::string error;
    auto model=Assets::importModel(fixtures/"external.gltf",fixtures,metadata,error);INFO(error);REQUIRE(model);
    REQUIRE(model->meshes.size()==1);CHECK(model->meshes[0].vertices.size()==6);CHECK(model->meshes[0].indices.size()==6);
    CHECK(model->meshes[0].submeshes.size()==2);CHECK(model->nodes.size()==3);CHECK(model->nodes[2].transform.scale.x<0);
    CHECK(model->meshes[0].bounds.maximum==glm::vec3(1,1,0));CHECK(model->images.size()==1);
    glm::mat4 mirrored(1);mirrored[0][0]=-2;mirrored[1][1]=3;mirrored[3]=glm::vec4(4,5,6,1);
    const auto world=Assets::modelWorldBounds(model->meshes[0].bounds,mirrored);
    CHECK(world.minimum==glm::vec3(2,5,6));CHECK(world.maximum==glm::vec3(4,8,6));
    auto normal=Assets::modelWorldNormal({0,0,1},mirrored);REQUIRE(normal);CHECK(*normal==glm::vec3(0,0,1));
    mirrored[0][0]=0;CHECK_FALSE(Assets::modelWorldNormal({0,0,1},mirrored));
    const auto mesh=model->meshes[0].id,material=model->materials[0].id;
    metadata.importSettings=model->settings;
    auto again=Assets::importModel(fixtures/"external.gltf",fixtures,metadata,error);REQUIRE(again);CHECK(again->meshes[0].id==mesh);CHECK(again->materials[0].id==material);
    auto embedded=Assets::importModel(fixtures/"embedded.glb",fixtures,metadata,error);INFO(error);REQUIRE(embedded);CHECK(embedded->meshes[0].id==mesh);CHECK(embedded->images[0].encoded==model->images[0].encoded);
    for(const auto* name:{"missing-buffer.gltf","missing-image.gltf","escape.gltf","network.gltf","bad-range.gltf","required-extension.gltf","bad-index.gltf","truncated.glb","invalid-json.gltf"}) {
        INFO(name);CHECK_FALSE(Assets::importModel(fixtures/name,fixtures,metadata,error));CHECK_FALSE(error.empty());
    }
}
TEST_CASE("Compact model cache validates geometry and reads legacy scalar caches", "[model-loading]")
{
    ModelFixture f;std::string error;
    auto model=Assets::importModel(f.assets/"external.gltf",f.assets,f.metadata,error);REQUIRE(model);
    const auto path=f.cache/"encoding.json";
    auto encoded=nlohmann::json::parse(Assets::serializeModel(*model));
    REQUIRE(encoded["meshes"][0]["geometryEncoding"]=="base64-le32");
    const auto write=[&]{std::ofstream file(path,std::ios::binary|std::ios::trunc);file<<encoded.dump();};
    write();auto compact=Assets::loadModel(path,error);INFO(error);REQUIRE(compact);
    CHECK(compact->meshes[0].vertices[1].position==model->meshes[0].vertices[1].position);
    CHECK(compact->meshes[0].vertices[1].normal==model->meshes[0].vertices[1].normal);
    CHECK(compact->meshes[0].indices==model->meshes[0].indices);CHECK(compact->images[0].encoded==model->images[0].encoded);
    {std::ofstream empty(path,std::ios::binary|std::ios::trunc);}
    CHECK_FALSE(Assets::loadModel(path,error));CHECK_FALSE(error.empty());
    const auto validImage=encoded["images"][0]["encodedBase64"];
    for(const auto& invalid:std::vector<std::string>{"A","=AAA","A=AA","AA=A","AA==AAAA","AA?=",std::string("AA")+"\xC3\xBF"}) {
        INFO(invalid);encoded["images"][0]["encodedBase64"]=invalid;write();CHECK_FALSE(Assets::loadModel(path,error));CHECK_FALSE(error.empty());
    }
    for(const auto& valid:std::vector<std::pair<std::string,std::vector<std::uint8_t>>>{{"",{}},{"AA==",{0}},{"AAE=",{0,1}},{"AAEC",{0,1,2}},{"/+/+",{255,239,254}}}) {
        encoded["images"][0]["encodedBase64"]=valid.first;write();auto decoded=Assets::loadModel(path,error);INFO(error);REQUIRE(decoded);CHECK(decoded->images[0].encoded==valid.second);
    }
    encoded["images"][0]["encodedBase64"]=validImage;
    auto& mesh=encoded["meshes"][0];mesh["vertexBytes"]="AAAA";write();CHECK_FALSE(Assets::loadModel(path,error));
    mesh.erase("geometryEncoding");mesh.erase("vertexBytes");mesh.erase("indexBytes");mesh["vertices"]=nlohmann::json::array();
    encoded["version"]=1;
    for(const auto& v:model->meshes[0].vertices)mesh["vertices"].push_back({v.position.x,v.position.y,v.position.z,v.normal.x,v.normal.y,v.normal.z,v.uv0.x,v.uv0.y});
    mesh["indices"]=model->meshes[0].indices;
    encoded["images"][0].erase("encodedBase64");encoded["images"][0]["bytes"]=model->images[0].encoded;
    write();auto legacy=Assets::loadModel(path,error);INFO(error);REQUIRE(legacy);
    CHECK(legacy->meshes[0].indices==model->meshes[0].indices);CHECK(legacy->images[0].encoded==model->images[0].encoded);
    mesh["indices"][0]=999999;write();CHECK_FALSE(Assets::loadModel(path,error));
}
TEST_CASE("Model queue commits converted dependency sensitive cache and preserves failures", "[model][assets][queue]")
{
    ModelFixture f;Assets::AssetImportQueue queue(f.assets,f.cache);
    auto run=[&] {queue.enqueue(*f.registry.find(f.metadata.id));queue.waitIdle();auto results=queue.drainCompleted();REQUIRE(results.size()==1);return results.front();};
    auto first=run();for(const auto& d:first.diagnostics)UNSCOPED_INFO(d.message);REQUIRE(first.succeeded);REQUIRE(queue.commit(first,f.registry));
    std::string error;auto model=Assets::loadModel(f.cache/first.cachePath,error);INFO(error);REQUIRE(model);CHECK(model->meshes.size()==1);
    const auto mesh=model->meshes[0].id;
    REQUIRE(f.registry.isValidReference(mesh,Assets::AssetType::Mesh));CHECK(f.registry.findByType(Assets::AssetType::Mesh).size()==1);
    CHECK(Assets::modelResourceOwner(f.registry,mesh)->id==f.metadata.id);
    auto meta=Assets::AssetMetadataSerializer::load(Assets::AssetMetadataSerializer::metaPathFor(f.assets/"external.gltf"));REQUIRE(meta);CHECK(meta.metadata->importSettings.contains("model.id/mesh/TwoSlots"));
    std::string database;REQUIRE(Assets::AssetDatabaseSerializer::serialize(f.registry,database));
    auto records=Assets::AssetDatabaseSerializer::deserialize(database);REQUIRE(records);
    Assets::AssetRegistry reopened;REQUIRE(reopened.replaceRecords(*records.records));CHECK(reopened.isValidReference(mesh,Assets::AssetType::Mesh));
    auto hit=run();REQUIRE(hit.succeeded);CHECK(hit.cacheHit);REQUIRE(queue.commit(hit,f.registry));
    {std::ofstream corrupt(f.cache/first.cachePath,std::ios::trunc);corrupt<<"{}";}
    auto repaired=run();REQUIRE(repaired.succeeded);CHECK_FALSE(repaired.cacheHit);REQUIRE(queue.commit(repaired,f.registry));
    // Publication rejects a source edit made after background processing finished.
    auto staleInputs=run();{std::ofstream change(f.assets/"triangle.bin",std::ios::app|std::ios::binary);change.put(0);}
    CHECK_FALSE(queue.commit(staleInputs,f.registry));
    std::filesystem::copy_file(fixtures/"triangle.bin",f.assets/"triangle.bin",std::filesystem::copy_options::overwrite_existing);
    // External buffer content participates in the key even when the .gltf file is unchanged.
    {std::fstream buffer(f.assets/"triangle.bin",std::ios::binary|std::ios::in|std::ios::out);float x=0.25F;buffer.write(reinterpret_cast<const char*>(&x),4);}
    auto changed=run();REQUIRE(changed.succeeded);CHECK_FALSE(changed.cacheHit);CHECK(changed.cachePath!=first.cachePath);REQUIRE(queue.commit(changed,f.registry));
    auto updated=Assets::loadModel(f.cache/changed.cachePath,error);REQUIRE(updated);CHECK(updated->meshes[0].id==mesh);
    CHECK(std::filesystem::exists(f.cache/first.cachePath));
    auto stale=run();queue.cancel(f.metadata.id);CHECK_FALSE(queue.commit(stale,f.registry));
    auto other=Assets::AssetImportQueue(f.assets,f.cache);CHECK_FALSE(other.commit(changed,f.registry));
    {std::ofstream bad(f.assets/"external.gltf",std::ios::trunc);bad<<"{";}
    auto failed=run();CHECK_FALSE(failed.succeeded);REQUIRE(queue.commit(failed,f.registry));CHECK(f.registry.find(f.metadata.id)->cachePath==changed.cachePath);CHECK(std::filesystem::exists(f.cache/changed.cachePath));
}
TEST_CASE("MeshRenderer registered persistence prefab and undo preserve slots and versions", "[model][editor][scene]")
{
    Editor::EditorServices services;auto& scene=services.editScene();auto e=scene.createEntity();
    REQUIRE(services.executeCommand(std::make_unique<Editor::AddComponentCommand>(e,"MeshRenderer")));
    const auto mesh=Core::Uuid::generate(),material=Core::Uuid::generate();
    REQUIRE(services.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(e,"MeshRenderer","mesh",mesh)));
    REQUIRE(services.executeCommand(std::make_unique<Editor::SetReflectedPropertyCommand>(e,"MeshRenderer","materials",std::vector<Core::Uuid>{material,{}})));
    REQUIRE(services.undo());CHECK(scene.getComponent<Scene::MeshRendererComponent>(e).materials.empty());REQUIRE(services.redo());
    const auto text=Scene::SceneSerializer::serialize(scene);auto loaded=Scene::SceneSerializer::deserialize(text);INFO(loaded.message);REQUIRE(loaded);CHECK(loaded.scene->getComponent<Scene::MeshRendererComponent>(e).materials[0]==material);
    Scene::Scene copied(scene);
    copied.getComponent<Scene::MeshRendererComponent>(e).materials[0]={};
    CHECK(scene.getComponent<Scene::MeshRendererComponent>(e).materials[0]==material);
    Scene::Scene assigned;assigned=scene;
    REQUIRE(assigned.removeComponent<Scene::MeshRendererComponent>(e));
    CHECK(scene.hasComponent<Scene::MeshRendererComponent>(e));
    std::string error;auto prefab=Scene::Prefab::capture(scene,e,error);REQUIRE(prefab);Scene::Scene target;auto instance=prefab->instantiateSpatial(target,{1,2,3},error);REQUIRE(instance);CHECK(target.getComponent<Scene::MeshRendererComponent>(*instance).meshAsset==mesh);
    REQUIRE(services.executeCommand(std::make_unique<Editor::DeleteEntityCommand>(e)));REQUIRE(services.undo());CHECK(scene.getComponent<Scene::MeshRendererComponent>(e).materials.size()==2);
    auto malformed=text;const auto at=malformed.find("version\\\":1");REQUIRE(at!=std::string::npos);malformed.replace(at,10,"version\\\":9");CHECK_FALSE(Scene::SceneSerializer::deserialize(malformed));
    CHECK(Scene::SceneSerializer::serialize(scene)==text);
}

TEST_CASE("Model names survive reorder removed resources diagnose and UTF8 input paths work", "[model][assets]")
{
    ModelFixture f;std::string error;
    auto initial=Assets::importModel(f.assets/"external.gltf",f.assets,f.metadata,error);REQUIRE(initial);
    auto metadata=f.metadata;metadata.importSettings=initial->settings;
    nlohmann::json source;{std::ifstream in(f.assets/"external.gltf");in>>source;}
    std::swap(source["materials"][0],source["materials"][1]);
    for(auto& primitive:source["meshes"][0]["primitives"])primitive["material"]=1-primitive["material"].get<int>();
    REQUIRE(Core::writeTextFileAtomic(f.assets/"external.gltf",source.dump()));
    auto reordered=Assets::importModel(f.assets/"external.gltf",f.assets,metadata,error);REQUIRE(reordered);
    CHECK(reordered->materials[1].id==initial->materials[0].id);CHECK(reordered->materials[0].id==initial->materials[1].id);
    source["materials"].erase(source["materials"].begin());
    for(auto& primitive:source["meshes"][0]["primitives"])primitive["material"]=0;
    REQUIRE(Core::writeTextFileAtomic(f.assets/"external.gltf",source.dump()));
    auto removed=Assets::importModel(f.assets/"external.gltf",f.assets,metadata,error);REQUIRE(removed);
    CHECK_FALSE(std::get<bool>(removed->settings.at("model.live/material/CutoutDoubleSided")));
    CHECK(removed->settings.at("model.id/material/CutoutDoubleSided")==metadata.importSettings.at("model.id/material/CutoutDoubleSided"));
    metadata.importSettings=removed->settings;REQUIRE(f.registry.updateMetadata(metadata));
    CHECK_FALSE(f.registry.find(initial->materials[1].id));
    const auto unicode=f.assets/std::filesystem::path(u8"Models 空间");std::filesystem::create_directories(unicode);
    for(const auto* name:{"external.gltf","triangle.bin","checker.png"})std::filesystem::copy_file(fixtures/name,unicode/name);
    auto localized=Assets::importModel(unicode/"external.gltf",f.assets,f.metadata,error);INFO(error);REQUIRE(localized);CHECK(Assets::modelInputsCurrent(*localized,f.assets));
    std::filesystem::copy_file(fixtures/"checker.png",unicode/std::filesystem::path(u8"贴图.png"));
    nlohmann::json escaped;{std::ifstream in(unicode/"external.gltf");in>>escaped;}
    escaped["images"][0]["uri"]="贴图.png";
    REQUIRE(Core::writeTextFileAtomic(unicode/"external.gltf",escaped.dump(-1,' ',true)));
    auto decoded=Assets::importModel(unicode/"external.gltf",f.assets,f.metadata,error);INFO(error);REQUIRE(decoded);CHECK(Assets::modelInputsCurrent(*decoded,f.assets));
}

TEST_CASE("Model placement hierarchy picking and cross folder relocation preserve references", "[model-workflow]")
{
    ModelFixture f;Assets::AssetImportQueue queue(f.assets,f.cache);queue.enqueue(*f.registry.find(f.metadata.id));queue.waitIdle();auto results=queue.drainCompleted();REQUIRE(results.size()==1);REQUIRE(results[0].succeeded);REQUIRE(queue.commit(results[0],f.registry));
    std::string error;const auto& model=*results[0].modelAsset;auto prefab=Assets::modelPrefab(model,error);INFO(error);REQUIRE(prefab);CHECK(prefab->scene.entityCount()==4);
    CHECK(prefab->validate(error));
    auto invalid=model;invalid.nodes[0].parent=0;CHECK_FALSE(Assets::modelPrefab(invalid,error));
    invalid=model;invalid.nodes[0].mesh=static_cast<int>(model.meshes.size());CHECK_FALSE(Assets::modelPrefab(invalid,error));
    invalid=model;invalid.nodes[0].transform.translation.x=std::numeric_limits<float>::infinity();CHECK_FALSE(Assets::modelPrefab(invalid,error));
    Editor::EditorServices services;auto command=std::make_unique<Editor::InstantiatePrefabCommand>(*prefab,glm::vec3(1,2,3));
    REQUIRE(services.executeCommand(std::move(command)));CHECK(services.editScene().entityCount()==4);REQUIRE(services.undo());CHECK(services.editScene().entityCount()==0);REQUIRE(services.redo());
    auto saved=Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(services.editScene()));REQUIRE(saved);CHECK(saved.scene->entityCount()==4);
    glm::mat4 world(1);world[0][0]=-2;world[3].z=3;
    auto hit=Assets::intersectModelBounds({{0,0,0},{1,1,0}},world,{{-.5F,.5F,10},{0,0,-1}});REQUIRE(hit);CHECK(*hit==7);
    CHECK_FALSE(Assets::intersectModelBounds({{0,0,0},{1,1,0}},world,{{3,3,10},{0,0,-1}}));
    Assets::AssetFileOperations operations(f.assets,f.registry);REQUIRE(operations.move(f.metadata.id,"Moved/Renamed.gltf"));
    auto metadata=Assets::AssetMetadataSerializer::load(f.assets/"Moved/Renamed.gltf.meta");REQUIRE(metadata);
    auto moved=Assets::importModel(f.assets/"Moved/Renamed.gltf",f.assets,*metadata.metadata,error);INFO(error);REQUIRE(moved);CHECK(moved->meshes[0].id==model.meshes[0].id);CHECK(moved->images[0].encoded==model.images[0].encoded);
    const auto* texture=f.registry.find(std::filesystem::path("checker.png"));REQUIRE(texture);const auto textureId=texture->id;
    REQUIRE(operations.move(textureId,"Textures/Renamed.png"));
    auto refreshed=Assets::importModel(f.assets/"Moved/Renamed.gltf",f.assets,*metadata.metadata,error);INFO(error);REQUIRE(refreshed);
    CHECK(refreshed->images[0].encoded==model.images[0].encoded);CHECK(refreshed->meshes[0].id==model.meshes[0].id);
}

TEST_CASE("AI instantiates validated cached models and rejects changed cache without importing", "[editor-ai][assistant-expansion][model-workflow]")
{
    ModelFixture f;
    Assets::AssetImportQueue queue(f.assets,f.cache); queue.enqueue(*f.registry.find(f.metadata.id)); queue.waitIdle();
    auto completed=queue.drainCompleted(); REQUIRE(completed.size()==1); REQUIRE(completed[0].succeeded); REQUIRE(queue.commit(completed[0],f.registry));
    Project::ProjectDefinition definition; definition.projectId=Core::Uuid::generate(); definition.name="AI model"; definition.paths.cache="Cache";
    Project::ProjectContext project(definition,f.root/"Game.arcproj");
    Editor::EditorServices services; REQUIRE(services.configureProjectScripting(project,f.registry));
    Editor::Assistant::ContextScope scope; scope.assets={f.metadata.id};
    const auto snapshot=Editor::Assistant::captureContext(project,services,f.registry,scope); REQUIRE(snapshot);
    using Json=nlohmann::json;
    AI::AIResponse response; response.text=Json{{"version",1},{"commands",Json::array({Json{{"id","asset.instantiate"},
        {"asset",f.metadata.id.toString()},{"positions",{{2,0,0},{4,0,0}}},{"localId","models"}}})}}.dump();
    auto result=Editor::Assistant::preparePlan(response,*snapshot.snapshot,project,services,f.registry); INFO(result.diagnostic.message); REQUIRE(result);
    REQUIRE(result.plan->receipt()->createdRoots.size()==2); CHECK(result.plan->changes().size()==8);
    SECTION("apply undo redo") {
        REQUIRE(result.plan->apply(project,services,true).code==Editor::Assistant::PlanError::None);
        CHECK(services.editScene().entityCount()==8); REQUIRE(services.undo()); CHECK(services.editScene().entityCount()==0); REQUIRE(services.redo());
    }
    SECTION("cache tampering invalidates preview") {
        std::ofstream(f.cache/completed[0].cachePath,std::ios::binary|std::ios::app)<<" ";
        CHECK(result.plan->apply(project,services,true).code==Editor::Assistant::PlanError::Stale);
        CHECK(services.editScene().entityCount()==0);
    }
}

TEST_CASE("Explicit collision resources survive import cache reuse and project isolation", "[physics23][assets]")
{
    ModelFixture f;f.metadata.importSettings["collision.static"]=true;
    REQUIRE(Assets::AssetMetadataSerializer::saveAtomic(f.metadata,Assets::AssetMetadataSerializer::metaPathFor(f.assets/"external.gltf")));
    REQUIRE(f.registry.updateMetadata(f.metadata));Assets::AssetImportQueue queue(f.assets,f.cache);
    auto run=[&]{queue.enqueue(*f.registry.find(f.metadata.id));queue.waitIdle();auto results=queue.drainCompleted();REQUIRE(results.size()==1);return results.front();};
    auto first=run();REQUIRE(first.succeeded);REQUIRE(queue.commit(first,f.registry));
    std::string error;auto model=Assets::loadModel(f.cache/first.cachePath,error);REQUIRE(model);
    REQUIRE(model->collisionMeshes.size()==model->meshes.size());REQUIRE_FALSE(model->collisionMeshes.empty());
    const auto id=model->collisionMeshes.begin()->first;
    REQUIRE(f.registry.isValidReference(id,Assets::AssetType::CollisionMesh));
    auto second=run();REQUIRE(second.succeeded);REQUIRE(second.cacheHit);REQUIRE(queue.commit(second,f.registry));
    Scene::Scene collisionScene;auto settings=collisionScene.physicsSettings();REQUIRE(collisionScene.setPhysicsSettings(settings));
    const auto entity=collisionScene.createEntity("Explicit terrain");auto& collider=collisionScene.addComponent<Scene::Collider3DComponent>(entity);collider.shape=4;collider.meshAsset=id;
    const auto scenePath=f.assets/"Collision.arcscene";REQUIRE(Scene::SceneSerializer::save(collisionScene,scenePath,&error));
    Assets::AssetMetadata sceneMeta;sceneMeta.id=Core::Uuid::generate();sceneMeta.type=Assets::AssetType::Scene;sceneMeta.importer="SceneImporter";sceneMeta.importerVersion=1;
    auto importers=Assets::AssetImporterRegistry::createDefaults();const auto* sceneImporter=importers.find("SceneImporter",1,Assets::AssetType::Scene);REQUIRE(sceneImporter);
    const auto sceneImport=sceneImporter->import({scenePath,sceneMeta,f.assets});REQUIRE(sceneImport.succeeded);
    REQUIRE(std::ranges::find(sceneImport.dependencies,id)!=sceneImport.dependencies.end());
    REQUIRE(f.registry.registerAsset(sceneMeta,"Collision.arcscene"));REQUIRE(f.registry.setDependencies(sceneMeta.id,sceneImport.dependencies));
    REQUIRE_FALSE(f.registry.findDependents(id).empty());
    auto prefab=Scene::Prefab::capture(collisionScene,entity,error);REQUIRE(prefab);const auto prefabPath=f.assets/"Terrain.arcprefab";REQUIRE(Scene::PrefabSerializer::save(*prefab,prefabPath,error));
    Assets::AssetMetadata prefabMeta;prefabMeta.id=Core::Uuid::generate();prefabMeta.type=Assets::AssetType::Prefab;
    const auto* prefabImporter=importers.find("PrefabImporter",1,Assets::AssetType::Prefab);REQUIRE(prefabImporter);
    const auto prefabImport=prefabImporter->import({prefabPath,prefabMeta,f.assets});REQUIRE(prefabImport.succeeded);
    REQUIRE(std::ranges::find(prefabImport.dependencies,id)!=prefabImport.dependencies.end());
    auto provider=Assets::collisionMeshProvider(f.assets,f.cache,f.root,f.registry);auto collision=provider(id,error);
    REQUIRE(collision);REQUIRE(collision->id==id);REQUIRE(collision->indices.size()==model->meshes.front().indices.size());
    REQUIRE(provider(id,error)==collision);
    Assets::AssetRegistry isolated;auto other=Assets::collisionMeshProvider(f.assets,f.cache,f.root,isolated);
    REQUIRE_FALSE(other(id,error));
    Assets::AssetFileOperations operations(f.assets,f.registry);REQUIRE(operations.move(f.metadata.id,"Moved/Terrain.gltf"));
    auto moved=run();REQUIRE(moved.succeeded);REQUIRE(queue.commit(moved,f.registry));REQUIRE(f.registry.isValidReference(id,Assets::AssetType::CollisionMesh));
    f.metadata.importSettings=f.registry.find(f.metadata.id)->importSettings;f.metadata.importSettings["collision.static"]=false;
    REQUIRE(Assets::AssetMetadataSerializer::saveAtomic(f.metadata,Assets::AssetMetadataSerializer::metaPathFor(f.assets/f.registry.find(f.metadata.id)->relativePath)));
    REQUIRE(f.registry.updateMetadata(f.metadata));auto removed=run();REQUIRE(removed.succeeded);REQUIRE(queue.commit(removed,f.registry));
    REQUIRE_FALSE(f.registry.find(id));
    auto current=Assets::collisionMeshProvider(f.assets,f.cache,f.root,f.registry);REQUIRE_FALSE(current(id,error));
    REQUIRE(collision->id==id); // Published runtime snapshot remains immutable and usable.
}

#include "FlipbookTests.inl"
#include "SpriteSheetTests.inl"

#include "models/SkeletalTests.inl"
#include "AnimationGraphTests.inl"
#include "BuiltinPrimitiveTests.inl"
#include "EditorEntityIconTests.inl"
#include "ViewportFilterTests.inl"
#include "EditorPickingTests.inl"

#ifdef _WIN32
// ArcTests builds the editor panel smoke hooks without the bgfx renderer.
#include "../src/ArcRenderer/Screenshot.inl"
#include "ScreenshotTests.inl"
#endif
