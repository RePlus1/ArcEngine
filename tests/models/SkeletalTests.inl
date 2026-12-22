#include "SkeletalFixture.h"
#include <Arc/Editor/SkeletonInspection.h>
#include <Arc/Animation/SkeletonQuery.h>
#include <Arc/Renderer/MeshBounds.h>
#include <Arc/Editor/SkeletonBindingCommand.h>
#include <Arc/Editor/SceneCommands.h>
#include <Arc/Scene/SceneSerializer.h>

namespace {
Arc::Tests::SkeletalFixture skeletalTestFixture(){return Arc::Tests::SkeletalFixture(std::filesystem::temp_directory_path()/("arc-a2-"+Arc::Core::Uuid::generate().toString()));}
}

TEST_CASE("Character skeleton owns all imported skin bindings and keeps instances separate", "[animation-a2][character-skin]") {
    using namespace Arc;
    auto fixture = skeletalTestFixture();
    auto& nodes = fixture.document["nodes"];
    nodes[0]["children"].push_back(nodes.size());
    nodes.push_back({{"name","OtherPart"},{"mesh",0},{"skin",0},{"translation",{.25F,0,0}}});
    fixture.write();
    std::string error;
    const auto model = fixture.load(error);
    INFO(error);
    REQUIRE(model);
    REQUIRE(model->skinnedMeshes.size() == 2);
    const auto prefab = Assets::modelPrefab(*model, error);
    REQUIRE(prefab);
    const auto roundtrip = Scene::PrefabSerializer::deserialize(Scene::PrefabSerializer::serialize(*prefab), error);
    REQUIRE(roundtrip);
    Scene::Scene scene("Two characters");
    const auto a = roundtrip->instantiateSpatial(scene, {2,0,0}, error);
    const auto b = roundtrip->instantiateSpatial(scene, {-5,0,0}, error);
    REQUIRE(a);
    REQUIRE(b);
    REQUIRE(scene.getComponent<Scene::SkeletonComponent>(*a).modelAsset == model->id);
    const auto& skeleton = model->skeletons.front();
    const auto left = Animation::characterSkinInfluences(scene, *a, *model, skeleton);
    const auto right = Animation::characterSkinInfluences(scene, *b, *model, skeleton);
    REQUIRE(left.size() == 2);
    REQUIRE(right.size() == 2);
    for (const auto& mesh : left)
    {
        CHECK(Animation::inspectSkinBinding(scene, mesh.entity, *model).owner == *a);
        CHECK(Animation::jointMeshInfluence(skeleton, 3, mesh) == Animation::JointMeshInfluence::Direct);
        CHECK(Animation::jointMeshInfluence(skeleton, 0, mesh) == Animation::JointMeshInfluence::Indirect);
        CHECK(Animation::jointMeshInfluence(skeleton, 1, mesh) == Animation::JointMeshInfluence::None);
    }
    const auto saved = Scene::SceneSerializer::deserialize(Scene::SceneSerializer::serialize(scene));
    REQUIRE(saved);
    CHECK(Animation::characterSkinInfluences(*saved.scene, *a, *model, skeleton).size() == 2);
    auto pose = std::make_shared<Animation::SkeletonPose>(Animation::referencePose(skeleton));
    pose->local[3].translation.x += 1;
    const auto preview = Animation::prepareCharacterPosePreview(scene, *a, *model, pose, error);
    REQUIRE(preview);
    REQUIRE(preview->skinPoses.size() == 2);
    for (const auto& entry : preview->skinPoses) {
        REQUIRE(entry.prepared);
        const auto resource = scene.getComponent<Scene::MeshRendererComponent>({entry.entity}).meshAsset;
        const auto binding = std::ranges::find(model->skinnedMeshes, resource, &Animation::SkinnedMesh::id);
        REQUIRE(binding != model->skinnedMeshes.end());
        CHECK(entry.prepared->matches(*binding, pose->revision));
        auto changed = *binding;
        changed.jointBounds.back().maximum.x += 1;
        CHECK_FALSE(entry.prepared->matches(changed, pose->revision));
        CHECK(std::ranges::none_of(right, [&](const auto& mesh) { return entry.entity == mesh.entity.id; }));
    }
    const auto tip = std::ranges::find(preview->joints, 3U, &Animation::CharacterPreviewJoint::node);
    REQUIRE(tip != preview->joints.end());
    CHECK(tip->parentJointNode == 2);
    CHECK(std::abs(tip->world[3].x - 3) < 1e-5F);
    auto obsolete = std::make_shared<Animation::SkeletonPose>(*pose);
    obsolete->revision ^= 1;
    CHECK_FALSE(Animation::prepareCharacterPosePreview(scene, *a, *model, obsolete, error));
}

TEST_CASE("Manual skin binding selects an explicit character and survives editor undo", "[animation-a2][character-skin]") {
    using namespace Arc;
    auto fixture = skeletalTestFixture();
    std::string error;
    const auto model = fixture.load(error);
    REQUIRE(model);
    const auto prefab = Assets::modelPrefab(*model, error);
    REQUIRE(prefab);
    Editor::EditorServices services;
    auto& scene = services.editScene();
    const auto owner = prefab->instantiateSpatial(scene, {}, error);
    REQUIRE(owner);
    const auto clothing = scene.createEntity("Clothing");
    const auto unrelated = scene.createEntity("Unrelated");
    auto& renderer = scene.addComponent<Scene::MeshRendererComponent>(clothing);
    renderer.meshAsset = model->skinnedMeshes.front().id;
    const auto mesh = renderer.meshAsset;
    const auto status = [&] { return Animation::inspectSkinBinding(scene, clothing, *model).status; };
    CHECK(status() == Animation::SkinBindingStatus::Unbound);
    CHECK_FALSE(services.executeCommand(std::make_unique<Editor::SetSkeletonOwnerCommand>(clothing, unrelated, mesh, &*model)));
    REQUIRE(services.executeCommand(std::make_unique<Editor::SetSkeletonOwnerCommand>(clothing, *owner, mesh, &*model)));
    CHECK(status() == Animation::SkinBindingStatus::Bound);
    REQUIRE(services.undo());
    CHECK(status() == Animation::SkinBindingStatus::Unbound);
    REQUIRE(services.redo());
    CHECK(status() == Animation::SkinBindingStatus::Bound);
    REQUIRE(services.executeCommand(std::make_unique<Editor::DeleteEntityCommand>(*owner)));
    CHECK(status() == Animation::SkinBindingStatus::InvalidOwner);
    REQUIRE(services.undo());
    CHECK(status() == Animation::SkinBindingStatus::Bound);
    REQUIRE(services.executeCommand(std::make_unique<Editor::SetSkeletonOwnerCommand>(clothing, Scene::Entity{}, mesh)));
    CHECK(status() == Animation::SkinBindingStatus::Unbound);
    scene.getComponent<Scene::MeshRendererComponent>(clothing).meshAsset = model->meshes.front().id;
    CHECK(status() == Animation::SkinBindingStatus::OrdinaryMesh);
}

TEST_CASE("Skinned bounds include mesh delta and parent transforms for picking", "[animation-a2][skinned-bounds]") {
    using namespace Arc;auto f=skeletalTestFixture();std::string error;auto model=f.load(error);REQUIRE(model);
    auto pose=Animation::referencePose(model->skeletons[0]);pose.local[1].translation.x+=2;
    pose.local[3].translation.y+=.7F;pose.local[3].rotation=glm::angleAxis(.4F,glm::vec3(0,0,1));
    Animation::SkinningPalette palette;REQUIRE(Animation::skinningPalette(model->skeletons[0],model->skinnedMeshes[0],pose,palette,error));
    const auto parent=glm::translate(glm::mat4(1),glm::vec3(4,-3,2))*glm::rotate(glm::mat4(1),.6F,glm::vec3(0,1,0))*glm::scale(glm::mat4(1),glm::vec3(-2,.5F,3));
    const auto world=parent*glm::translate(glm::mat4(1),glm::vec3(.25F,1,0));
    const auto mapping=world*palette.meshDelta;
    const auto bounds=Rendering::transformedMeshBounds(palette.bounds,mapping);REQUIRE(bounds);
    for(std::size_t i=0;i<model->meshes[0].vertices.size();++i){
        const auto vertex=Animation::skinVertex(model->meshes[0].vertices[i],model->skinnedMeshes[0].influences[i],palette,mapping);REQUIRE(vertex);
        for(int axis=0;axis<3;++axis){CHECK(vertex->position[axis]>=bounds->minimum[axis]-1e-5F);CHECK(vertex->position[axis]<=bounds->maximum[axis]+1e-5F);}
    }
    const auto center=(palette.bounds.minimum+palette.bounds.maximum)*.5F;
    const auto origin=glm::vec3(mapping*glm::vec4(center+glm::vec3(0,0,5),1));
    const auto direction=glm::normalize(glm::vec3(mapping*glm::vec4(0,0,-1,0)));
    CHECK(Assets::intersectModelBounds(palette.bounds,mapping,{origin,direction}).has_value());
    CHECK(Assets::intersectModelBounds(*bounds,glm::mat4(1),{origin,direction}).has_value());
}

TEST_CASE("Mesh bounds reject invalid mappings and preserve tiny valid model units", "[animation-a2][skinned-bounds]") {
    using namespace Arc;Assets::ModelBounds bounds{{-1,-2,-3},{1,2,3}};glm::mat4 world(1);
    SECTION("tiny units"){world=glm::scale(world,glm::vec3(.00374550698F));REQUIRE(Rendering::transformedMeshBounds(bounds,world));return;}
    SECTION("singular"){world[0]=glm::vec4(0);}
    SECTION("perspective"){world[0][3]=.1F;}
    SECTION("nonfinite mapping"){world[3].x=std::numeric_limits<float>::quiet_NaN();}
    SECTION("reversed bounds"){bounds.minimum.x=2;}
    SECTION("nonfinite bounds"){bounds.maximum.y=std::numeric_limits<float>::infinity();}
    SECTION("overflow"){bounds.maximum.x=std::numeric_limits<float>::max();world=glm::scale(world,glm::vec3(2));}
    CHECK_FALSE(Rendering::transformedMeshBounds(bounds,world));
}

TEST_CASE("A2 imports glTF and GLB skeleton bindings weights and all channel interpolation modes", "[animation-a2]") {
    using namespace Arc;auto f=skeletalTestFixture();std::string error;auto model=f.load(error);INFO(error);REQUIRE(model);
    REQUIRE(model->skeletons.size()==1);REQUIRE(model->skinnedMeshes.size()==1);REQUIRE(model->animations.size()==1);
    const auto& s=model->skeletons[0];CHECK(s.nodes.size()==4);CHECK(s.joints==std::vector<std::uint32_t>{2,3});
    CHECK(model->nodes[1].skin==0);CHECK(model->skinnedMeshes[0].influences.size()==4);CHECK(model->animations[0].duration==1);
    REQUIRE(model->animations[0].channels.size()==3);
    CHECK(model->animations[0].channels[0].interpolation==Animation::Interpolation::Linear);
    CHECK(model->animations[0].channels[1].interpolation==Animation::Interpolation::Step);
    CHECK(model->animations[0].channels[2].interpolation==Animation::Interpolation::CubicSpline);
    CHECK(model->animations[0].channels[2].values.size()==6);
    f.glb();auto binary=Assets::importModel(f.root/"rig.glb",f.root,f.metadata,error);INFO(error);REQUIRE(binary);CHECK(binary->skinnedMeshes[0].influences.size()==4);
    const auto cache=f.root/"model.json";std::ofstream(cache)<<Assets::serializeModel(*model);auto restored=Assets::loadModel(cache,error);INFO(error);REQUIRE(restored);
    CHECK(restored->skeletons[0].id==s.id);CHECK(Animation::skeletonRevision(restored->skeletons[0])==Animation::skeletonRevision(s));CHECK(restored->animations[0].channels[2].values.size()==6);
}

TEST_CASE("A2 accepts 516 joints and preserves the highest weight index across model cache", "[animation-a2][skin-joint-limit]")
{
    using namespace Arc;
    auto fixture = skeletalTestFixture();
    std::string error;
    SECTION("maximum uses unsigned short indices above 255")
    {
        fixture.writeJointGrid(516);
        const auto model = fixture.load(error);
        INFO(error);
        REQUIRE(model);
        fixture.glb();
        const auto binary = Assets::importModel(fixture.root/"rig.glb", fixture.root, fixture.metadata, error);
        REQUIRE(binary);
        const auto cache = fixture.root/"grid.json";
        std::ofstream(cache) << Assets::serializeModel(*binary);
        const auto loaded = Assets::loadModel(cache, error);
        INFO(error);
        REQUIRE(loaded);
        const auto& skeleton = loaded->skeletons.front();
        const auto& binding = loaded->skinnedMeshes.front();
        REQUIRE(skeleton.joints.size() == 516);
        REQUIRE(binding.influences.back().joints[0] == 515);
        REQUIRE(std::ranges::all_of(binding.jointUsed, [](bool used) { return used; }));
        auto pose = Animation::referencePose(skeleton);
        pose.local[skeleton.joints[515]].translation.y += .75F;
        Animation::SkinningPalette palette;
        REQUIRE(Animation::skinningPalette(skeleton, binding, pose, palette, error));
        const auto& mesh = loaded->meshes.front();
        const auto tip = Animation::skinVertex(mesh.vertices.back(), binding.influences.back(), palette);
        const auto first = Animation::skinVertex(mesh.vertices.front(), binding.influences.front(), palette);
        REQUIRE(tip);
        REQUIRE(first);
        CHECK(glm::length(tip->position - mesh.vertices.back().position - glm::vec3(0,.75F,0)) < 1e-5F);
        CHECK(glm::length(first->position - mesh.vertices.front().position) < 1e-5F);
        auto bad = nlohmann::json::parse(Assets::serializeModel(*loaded));
        bad["skins"][0]["influences"][0][0][0] = 516;
        std::ofstream(cache) << bad.dump();
        CHECK_FALSE(Assets::loadModel(cache, error));
    }
    SECTION("517 distinct joints are rejected on import")
    {
        fixture.writeJointGrid(517);
        CHECK_FALSE(fixture.load(error));
        CHECK(error.find("1..516 joints") != std::string::npos);
    }
}
TEST_CASE("A2 reference skin matches CPU mesh with nonidentity mesh node and inverse binds", "[animation-a2]") {
    using namespace Arc;auto f=skeletalTestFixture();std::string error;auto model=f.load(error);REQUIRE(model);
    const auto& s=model->skeletons[0];const auto& binding=model->skinnedMeshes[0];const auto& mesh=model->meshes[0];Animation::SkinningPalette palette;
    REQUIRE(Animation::skinningPalette(s,binding,Animation::referencePose(s),palette,error));
    for(std::size_t i=0;i<mesh.vertices.size();++i){auto v=Animation::skinVertex(mesh.vertices[i],binding.influences[i],palette);REQUIRE(v);CHECK(glm::length(v->position-mesh.vertices[i].position)<1e-5F);CHECK(glm::length(v->normal-mesh.vertices[i].normal)<1e-5F);}
}
TEST_CASE("A2 independent poses include mesh-node delta inverse-transpose normals and conservative bounds", "[animation-a2]") {
    using namespace Arc;auto f=skeletalTestFixture();std::string error;auto model=f.load(error);REQUIRE(model);const auto& s=model->skeletons[0];const auto& binding=model->skinnedMeshes[0];
    auto a=Animation::referencePose(s),b=a;a.local[3].translation.y+=.5F;a.local[3].scale={2,1,.5F};
    Animation::SkinningPalette pa,pb;REQUIRE(Animation::skinningPalette(s,binding,a,pa,error));REQUIRE(Animation::skinningPalette(s,binding,b,pb,error));
    const auto& mesh=model->meshes[0];for(std::size_t i=0;i<mesh.vertices.size();++i){auto va=Animation::skinVertex(mesh.vertices[i],binding.influences[i],pa);auto vb=Animation::skinVertex(mesh.vertices[i],binding.influences[i],pb);REQUIRE(va);REQUIRE(vb);if(i>=2){CHECK(glm::length(va->position-vb->position)>.2F);const auto expected=glm::normalize(glm::vec3(.5F,1,2)*binding.influences[i].weights.x+glm::vec3(1)*binding.influences[i].weights.y);CHECK(glm::length(va->normal-expected)<1e-5F);}else CHECK(glm::length(va->position-vb->position)<1e-5F);for(int axis=0;axis<3;++axis){CHECK(va->position[axis]>=pa.bounds.minimum[axis]-1e-5F);CHECK(va->position[axis]<=pa.bounds.maximum[axis]+1e-5F);}}
    b.local[1].translation.x+=2;REQUIRE(Animation::skinningPalette(s,binding,b,pb,error));auto v=Animation::skinVertex(mesh.vertices[2],binding.influences[2],pb,pb.meshDelta);REQUIRE(v);CHECK(glm::length(v->position-mesh.vertices[2].position)<1e-5F);
    Animation::SkinInfluence blend;blend.joints={0,1,0,0};blend.weights={.25F,.75F,0,0};auto mixed=Animation::skinVertex(mesh.vertices[2],blend,pa);REQUIRE(mixed);CHECK(std::isfinite(mixed->normal.x));
}
TEST_CASE("A2 invalid pose and skeleton topology fail atomically", "[animation-a2]") {
    using namespace Arc;auto f=skeletalTestFixture();std::string error;auto model=f.load(error);REQUIRE(model);auto s=model->skeletons[0];auto pose=Animation::referencePose(s);auto binding=model->skinnedMeshes[0];Animation::SkinningPalette out;out.meshDelta[3].x=42;
    SECTION("zero scale"){pose.local[3].scale.x=0;}
    SECTION("invalid quaternion"){pose.local[3].rotation={0,0,0,0};}
    SECTION("different skeleton"){pose.skeleton=Core::Uuid::generate();}
    SECTION("old revision"){s.nodes[3].rest.translation.x+=1;}
    SECTION("cycle"){s.nodes[2].parent=3;}
    SECTION("invalid inverse bind"){s.inverseBind[0]=glm::mat4(0);}
    CHECK_FALSE(Animation::skinningPalette(s,binding,pose,out,error));CHECK_FALSE(error.empty());CHECK(out.meshDelta[3].x==42);
}
TEST_CASE("A2 rejects bad skin inputs and animation sampler data", "[animation-a2]") {
    using namespace Arc;auto f=skeletalTestFixture();
    SECTION("missing weights"){f.document["meshes"][0]["primitives"][0]["attributes"].erase("WEIGHTS_0");}
    SECTION("duplicate joint"){f.document["skins"][0]["joints"]={2,2};}
    SECTION("wrong inverse bind count"){f.document["accessors"][5]["count"]=1;}
    SECTION("additional weights"){auto& a=f.document["meshes"][0]["primitives"][0]["attributes"];a["WEIGHTS_1"]=a["WEIGHTS_0"];}
    SECTION("morph channel"){f.document["animations"][0]["channels"][0]["target"]["path"]="weights";}
    SECTION("cubic output layout"){f.document["accessors"][9]["count"]=2;}
    SECTION("joint out of range"){auto id=f.document["meshes"][0]["primitives"][0]["attributes"]["JOINTS_0"].get<unsigned>();auto view=f.document["accessors"][id]["bufferView"].get<unsigned>();f.bytes[f.document["bufferViews"][view]["byteOffset"].get<unsigned>()]=63;}
    SECTION("zero weights"){auto id=f.document["meshes"][0]["primitives"][0]["attributes"]["WEIGHTS_0"].get<unsigned>();auto view=f.document["accessors"][id]["bufferView"].get<unsigned>();auto offset=f.document["bufferViews"][view]["byteOffset"].get<unsigned>();std::memset(f.bytes.data()+offset,0,16);}
    SECTION("duplicate times"){const auto view=f.document["accessors"][6]["bufferView"].get<unsigned>();auto offset=f.document["bufferViews"][view]["byteOffset"].get<unsigned>();std::memset(f.bytes.data()+offset+4,0,4);}
    f.write();std::string error;CHECK_FALSE(f.load(error));CHECK_FALSE(error.empty());
}
TEST_CASE("A2 cache rejects skeletal corruption while static v2 remains readable", "[animation-a2]") {
    using namespace Arc;auto f=skeletalTestFixture();std::string error;auto model=f.load(error);REQUIRE(model);auto j=nlohmann::json::parse(Assets::serializeModel(*model));
    SECTION("joint index outside owning skeleton"){j["skins"][0]["influences"][0][0][0]=2;}
    SECTION("clip quaternion"){j["clips"][0]["channels"][1]["values"][0]={0,0,0,0};}
    SECTION("channel node"){j["clips"][0]["channels"][0]["node"]=999;}
    SECTION("wrong skin owner"){j["nodes"][1]["skin"]=99;}
    SECTION("unknown skeleton"){j["skins"][0]["skeleton"]=Core::Uuid::generate().toString();}
    SECTION("negative weight"){j["skins"][0]["influences"][0][1][0]=-1;}
    const auto path=f.root/"bad-cache.json";std::ofstream(path)<<j.dump();CHECK_FALSE(Assets::loadModel(path,error));CHECK_FALSE(error.empty());
    j.erase("skeletons");j.erase("skins");j.erase("clips");for(auto& n:j["nodes"])n.erase("skin");j["version"]=2;std::ofstream(path)<<j.dump();auto legacy=Assets::loadModel(path,error);INFO(error);REQUIRE(legacy);CHECK(legacy->skeletons.empty());
}
TEST_CASE("A2 catalog identities survive reimport and removed resources become tombstones", "[animation-a2]") {
    using namespace Arc;auto f=skeletalTestFixture();std::string error;auto first=f.load(error);REQUIRE(first);f.metadata.importSettings=first->settings;auto again=f.load(error);REQUIRE(again);CHECK(again->skeletons[0].id==first->skeletons[0].id);CHECK(again->skinnedMeshes[0].id==first->skinnedMeshes[0].id);CHECK(again->animations[0].id==first->animations[0].id);
    Assets::AssetRegistry registry;REQUIRE(registry.registerAsset(f.metadata,"rig.gltf"));CHECK(registry.findByType(Assets::AssetType::Skeleton).size()==1);CHECK(registry.findByType(Assets::AssetType::SkinnedMesh).size()==1);CHECK(registry.isValidReference(first->skinnedMeshes[0].id,Assets::AssetType::Mesh));CHECK(Assets::modelResourceOwner(registry,first->animations[0].id)->id==f.metadata.id);
    f.document["skins"][0]["name"]="Replacement";f.write();auto replaced=f.load(error);REQUIRE(replaced);CHECK(replaced->skeletons[0].id!=first->skeletons[0].id);f.metadata.importSettings=replaced->settings;REQUIRE(registry.updateMetadata(f.metadata));CHECK(registry.find(first->skeletons[0].id)==nullptr);
    auto prefab=Assets::modelPrefab(*first,error);INFO(error);REQUIRE(prefab);CHECK(prefab->scene.entityCount()==3);bool found=false;for(auto e:prefab->scene.borrowEntities())if(prefab->scene.hasComponent<Scene::MeshRendererComponent>(e)){CHECK(prefab->scene.getComponent<Scene::MeshRendererComponent>(e).meshAsset==first->skinnedMeshes[0].id);found=true;}CHECK(found);
}
TEST_CASE("A2 normalized integer weights import without dropping influences", "[animation-a2]") {
    using namespace Arc;auto f=skeletalTestFixture();const std::uint8_t data[]={255,0,0,0,255,0,0,0,128,127,0,0,255,0,0,0};auto accessor=f.accessor(data,sizeof(data),"VEC4",5121,4);f.document["accessors"][accessor]["normalized"]=true;f.document["meshes"][0]["primitives"][0]["attributes"]["WEIGHTS_0"]=accessor;f.write();std::string error;auto model=f.load(error);INFO(error);REQUIRE(model);const auto& w=model->skinnedMeshes[0].influences[2];CHECK(std::abs(w.weights.x+w.weights.y-1)<1e-6F);CHECK(w.weights.y>0.49F);
}
TEST_CASE("A2 attachment query returns model-root space without scene bone entities", "[animation-a2]") {
    using namespace Arc;auto f=skeletalTestFixture();std::string error;auto model=f.load(error);REQUIRE(model);auto pose=Animation::referencePose(model->skeletons[0]);
    auto joint=Animation::jointModelTransform(model->skeletons[0],pose,1,error);REQUIRE(joint);CHECK(glm::length(glm::vec3((*joint)[3])-glm::vec3(0,1,0))<1e-5F);
    pose.local[0].translation.x=3;pose.local[3].translation.y=2;joint=Animation::jointModelTransform(model->skeletons[0],pose,1,error);REQUIRE(joint);CHECK(glm::length(glm::vec3((*joint)[3])-glm::vec3(3,2,0))<1e-5F);
    CHECK_FALSE(Animation::jointModelTransform(model->skeletons[0],pose,2,error));CHECK_FALSE(error.empty());
}
TEST_CASE("A2 import queue publishes typed dependencies and rejects stale poses after real reimport", "[animation-a2]") {
    using namespace Arc;const auto root=std::filesystem::temp_directory_path()/("arc-a2-project-"+Core::Uuid::generate().toString());
    Project::ProjectDefinition definition;definition.projectId=Core::Uuid::generate();definition.name="A2";Project::ProjectContext project(definition,root/"Game.arcproj");Tests::SkeletalFixture f(project.assetsPath());
    std::string error;REQUIRE(Assets::AssetMetadataSerializer::saveAtomic(f.metadata,Assets::AssetMetadataSerializer::metaPathFor(f.root/"rig.gltf"),&error));Assets::AssetRegistry registry;REQUIRE(registry.registerAsset(f.metadata,"rig.gltf"));
    Assets::AssetImportQueue queue(f.root,project.cachePath());queue.enqueue(*registry.find(f.metadata.id));queue.waitIdle();auto results=queue.drainCompleted();REQUIRE(results.size()==1);INFO(results[0].diagnostics.size());REQUIRE(results[0].succeeded);REQUIRE(queue.commit(results[0],registry));
    REQUIRE(registry.findByType(Assets::AssetType::SkinnedMesh).size()==1);const auto skin=registry.findByType(Assets::AssetType::SkinnedMesh)[0]->id;
    auto snapshot=Editor::inspectSkeletalModel(project,registry,skin,error);INFO(error);REQUIRE(snapshot);auto oldPose=Animation::referencePose(snapshot->skeletons[0]);
    REQUIRE(registry.find(skin));CHECK(registry.find(skin)->dependencies.size()==3);REQUIRE(registry.findByType(Assets::AssetType::AnimationClip).size()==1);CHECK(registry.findByType(Assets::AssetType::AnimationClip)[0]->dependencies.size()==2);
    auto consumer=registry.registerAsset(Assets::AssetType::Scene,"Consumer.arcscene");REQUIRE(consumer);REQUIRE(registry.setDependencies(*consumer,{skin}));REQUIRE(registry.setImportStatus(*consumer,Assets::AssetImportStatus::Ready));
    f.document["nodes"][3]["translation"]={0,2,0};f.write();queue.enqueue(*registry.find(f.metadata.id));queue.waitIdle();results=queue.drainCompleted();REQUIRE(results.size()==1);REQUIRE(results[0].succeeded);REQUIRE(queue.commit(results[0],registry));
    CHECK(registry.find(*consumer)->status==Assets::AssetImportStatus::NotImported);auto changed=Editor::inspectSkeletalModel(project,registry,skin,error);REQUIRE(changed);CHECK(changed->skeletons[0].id==snapshot->skeletons[0].id);
    Animation::SkinningPalette palette;CHECK_FALSE(Animation::skinningPalette(changed->skeletons[0],changed->skinnedMeshes[0],oldPose,palette,error));REQUIRE(Animation::skinningPalette(changed->skeletons[0],changed->skinnedMeshes[0],Animation::referencePose(changed->skeletons[0]),palette,error));
    Assets::AssetRegistry anotherProject;CHECK_FALSE(Editor::inspectSkeletalModel(project,anotherProject,skin,error));
}
TEST_CASE("Small model units preserve matrix TRS and skinning through scaled mesh nodes", "[animation-a2][model-unit-scale]") {
    using namespace Arc;
    for(float scale:{.00374550698F,.001F,-.00374550698F}){
        CAPTURE(scale);auto f=skeletalTestFixture();
        f.document["nodes"][0]["matrix"]={scale,0,0,0, 0,0,-scale,0, 0,scale,0,0, 0,0,0,1};
        f.document["nodes"][1]["scale"]={.22F,.22F,.22F};
        const auto view=f.document["accessors"][5]["bufferView"].get<unsigned>();const auto offset=f.document["bufferViews"][view]["byteOffset"].get<unsigned>();
        for(unsigned joint=0;joint<2;++joint)for(unsigned diagonal:{0u,5u,10u}){const float value=.22F;std::memcpy(f.bytes.data()+offset+(joint*16+diagonal)*4,&value,4);}
        f.write();std::string error;auto model=f.load(error);INFO(error);REQUIRE(model);
        Animation::SkinningPalette palette;REQUIRE(Animation::skinningPalette(model->skeletons[0],model->skinnedMeshes[0],Animation::referencePose(model->skeletons[0]),palette,error));
        for(std::size_t i=0;i<model->meshes[0].vertices.size();++i){auto v=Animation::skinVertex(model->meshes[0].vertices[i],model->skinnedMeshes[0].influences[i],palette);REQUIRE(v);CHECK(glm::length(v->position-model->meshes[0].vertices[i].position)<1e-4F);}
    }
}
TEST_CASE("Unit-independent matrix checks still reject singular shear and perspective", "[animation-a2][model-unit-scale]") {
    using namespace Arc;auto f=skeletalTestFixture();constexpr float s=.00374550698F;
    f.document["nodes"][0]["matrix"]={s,0,0,0, 0,s,0,0, 0,0,s,0, 0,0,0,1};
    SECTION("singular"){f.document["nodes"][0]["matrix"][5]=0;}
    SECTION("shear"){f.document["nodes"][0]["matrix"][4]=.001F;}
    SECTION("perspective"){f.document["nodes"][0]["matrix"][3]=.1F;}
    f.write();std::string error;CHECK_FALSE(f.load(error));CHECK_FALSE(error.empty());
    auto tiny=glm::scale(glm::mat4(1),glm::vec3(.001F));CHECK(Animation::invertibleAffine(tiny));
    tiny[1]=glm::vec4(.001F,1e-12F,0,0);CHECK_FALSE(Animation::invertibleAffine(tiny));
}
