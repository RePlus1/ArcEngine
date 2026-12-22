#include <Arc/Editor/ModelCollision.h>
#include <Arc/Project/ProjectSerializer.h>
#include <Arc/Assets/AssetImportQueue.h>
#include <optional>

namespace
{
struct ModelCollisionFixture final
{
    std::filesystem::path root=std::filesystem::temp_directory_path()/("arc-model-collision-"+Arc::Core::Uuid::generate().toString());
    Arc::Assets::AssetRegistry assets;
    static Arc::Project::ProjectDefinition definition()
    {Arc::Project::ProjectDefinition result;result.projectId=Arc::Core::Uuid::generate();result.name="Model Collision";return result;}
    Arc::Project::ProjectContext project{definition(),root/"Game.arcproj"};
    Arc::Editor::EditorServices services;
    Arc::Scene::Entity entity;
    Arc::Core::Uuid model;
    std::shared_ptr<Arc::Editor::ModelCollisionCommandStatus> lastStatus;
    explicit ModelCollisionFixture(std::optional<glm::vec3> singleCubeCentre = {},glm::vec3 singleCubeHalfSize = {.5F,1,.25F})
    {
        using namespace Arc;
        std::filesystem::create_directories(project.assetsPath());
        std::string error;REQUIRE(Project::ProjectSerializer::saveAtomic(project.definition(),project.projectFile(),&error));
        std::vector<glm::vec3> positions;
        if(singleCubeCentre)for(int i=0;i<8;++i)positions.push_back(*singleCubeCentre+singleCubeHalfSize*glm::vec3(i&1?1:-1,i&2?1:-1,i&4?1:-1));
        else for(float centre:{2.0F,6.0F})for(int i=0;i<8;++i)positions.push_back(glm::vec3(centre,1,-1)+glm::vec3(i&1?1:-1,i&2?1:-1,i&4?1:-1));
        const std::vector<std::uint32_t> cube={0,2,1,1,2,3,4,5,6,5,7,6,0,1,4,1,5,4,2,6,3,3,6,7,0,4,2,2,4,6,1,3,5,3,7,5};
        std::vector<std::uint32_t> indices=cube;if(!singleCubeCentre)for(auto index:cube)indices.push_back(index+8);
        {
            std::ofstream buffer(project.assetsPath()/"cubes.bin",std::ios::binary);
            for(auto point:positions)for(int i=0;i<3;++i)buffer.write(reinterpret_cast<const char*>(&point[i]),sizeof(float));
            buffer.write(reinterpret_cast<const char*>(indices.data()),static_cast<std::streamsize>(indices.size()*4));
        }
        using J=nlohmann::json;
        J document={
            {"asset",{{"version","2.0"}}},{"scene",0},{"scenes",J::array({{{"nodes",J::array({0})}}})},
            {"nodes",J::array({{{"mesh",0}}})},
            {"buffers",J::array({{{"uri","cubes.bin"},{"byteLength",480}}})},
            {"bufferViews",J::array({{{"buffer",0},{"byteOffset",0},{"byteLength",192}},{{"buffer",0},{"byteOffset",192},{"byteLength",288}}})},
            {"accessors",J::array({{{"bufferView",0},{"componentType",5126},{"count",16},{"type","VEC3"}},
                {{"bufferView",1},{"byteOffset",0},{"componentType",5125},{"count",36},{"type","SCALAR"}},
                {{"bufferView",1},{"byteOffset",144},{"componentType",5125},{"count",36},{"type","SCALAR"}}})},
            {"meshes",J::array({{{"name","OffsetCubes"},{"primitives",J::array({
                {{"attributes",{{"POSITION",0}}},{"indices",1}},{{"attributes",{{"POSITION",0}}},{"indices",2}}})}}})}};
        if(singleCubeCentre) {
            document["buffers"][0]["byteLength"]=positions.size()*12+indices.size()*4;
            document["bufferViews"][0]["byteLength"]=positions.size()*12;
            document["bufferViews"][1]["byteOffset"]=positions.size()*12;
            document["bufferViews"][1]["byteLength"]=indices.size()*4;
            document["accessors"][0]["count"]=positions.size();document["accessors"].erase(2);
            document["meshes"][0]["primitives"].erase(1);
        }
        {std::ofstream output(project.assetsPath()/"cubes.gltf");output<<document;}
        REQUIRE(Assets::AssetScanner(project.assetsPath(),assets).scan().succeeded());model=assets.find(std::filesystem::path("cubes.gltf"))->id;
        Assets::AssetImportQueue queue(project.assetsPath(),project.cachePath());queue.enqueue(*assets.find(model));queue.waitIdle();
        auto completed=queue.drainCompleted();REQUIRE(completed.size()==1);INFO(completed[0].diagnostics.size());REQUIRE(completed[0].succeeded);REQUIRE(queue.commit(completed[0],assets));
        REQUIRE(completed[0].modelAsset);entity=services.editScene().createEntity("Collision source");
        services.editScene().addComponent<Scene::MeshRendererComponent>(entity).meshAsset=completed[0].modelAsset->meshes.front().id;
        REQUIRE(services.configureProjectScripting(project,assets));
    }
    Arc::Editor::ModelCollisionPreview preview(Arc::Editor::ModelCollisionShape shape,int submesh=-1)
    {
        Arc::Editor::ModelCollisionRequest request;request.entity=entity;request.shape=shape;request.submesh=submesh;
        return Arc::Editor::previewModelCollision(Arc::Editor::captureModelCollisionContext(services,project,assets),request);
    }
    bool apply(const Arc::Editor::ModelCollisionPreview& preview)
    {
        lastStatus=std::make_shared<Arc::Editor::ModelCollisionCommandStatus>();
        const bool applied=services.executeCommand(std::make_unique<Arc::Editor::GenerateModelCollisionCommand>(project,assets,preview,lastStatus));
        if(!applied)std::cerr<<"Model collision command: "<<lastStatus->message<<'\n';
        return applied;
    }
    // Fixtures and authored collision resources are retained; never delete directories.
};
}
