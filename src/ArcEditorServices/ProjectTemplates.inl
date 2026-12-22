#include <Arc/Editor/ProjectTemplates.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Core/License.h>
#include <array>
namespace Arc::Editor {
std::span<const ProjectTemplate> projectTemplates() {
    static constexpr std::array values={ProjectTemplate{"blank-2d",{},{},false},ProjectTemplate{"blank-3d",{},{},true},
        ProjectTemplate{"sample-game","SampleGame","SampleGame.arcproj",false},
        ProjectTemplate{"spatial","SpatialSample","SpatialSample.arcproj",true},
        ProjectTemplate{"models","ModelSample","ModelSample.arcproj",true},
        ProjectTemplate{"logic-graph","LogicGraphSample","LogicGraphSample.arcproj",false}};
    return values;
}
bool createProjectFromTemplate(Project::ProjectService& service,const std::filesystem::path& file,
    std::string name,std::string_view id,const std::filesystem::path& examples,std::string& error) {
    const auto found=std::find_if(projectTemplates().begin(),projectTemplates().end(),[&](const auto& t){return t.id==id;});
    if(service.hasOpenProject() || !file.is_absolute() || file.extension()!=".arcproj" || file.filename().empty()
        || name.empty() || name.size()>128 || found==projectTemplates().end()){error="A known template, new absolute .arcproj path and closed project are required";return false;}
    const auto destination=file.parent_path();std::filesystem::path staging;
    try {
        if(std::filesystem::exists(destination)){error="Template destination directory already exists; nothing was replaced";return false;}
        if(!std::filesystem::is_directory(destination.parent_path())){error="Template parent directory must exist";return false;}
        staging=destination.parent_path()/(".arc-template-"+Core::Uuid::generate().toString());
        Project::ProjectService candidate;if(!candidate.create(staging/file.filename(),name,&error))return false;
        auto definition=candidate.context()->definition();
        if(found->exampleDirectory.empty()) {
            Scene::Scene scene(name);const auto camera=scene.createEntity("Camera");
            auto& c=scene.addComponent<Scene::CameraComponent>(camera);c.primary=true;
            if(found->spatial){c.projectionMode=1;c.nearPlane=0.1F;c.farPlane=1000;scene.getComponent<Scene::TransformComponent>(camera).translation.z=5;}
            const auto path=candidate.context()->scenesPath()/"Main.arcscene";
            if(!Scene::SceneSerializer::save(scene,path,&error))return false;
            Assets::AssetMetadata meta;meta.id=Core::Uuid::generate();meta.type=Assets::AssetType::Scene;meta.importer="SceneImporter";meta.importerVersion=1;
            if(!Assets::AssetMetadataSerializer::saveAtomic(meta,Assets::AssetMetadataSerializer::metaPathFor(path),&error))return false;
            definition.startupScene=meta.id;
        } else {
            const auto source=std::filesystem::canonical(examples)/found->exampleDirectory;
            if(std::filesystem::is_symlink(std::filesystem::symlink_status(source)))throw std::runtime_error("Template cannot be a symbolic link");
            const auto loaded=Project::ProjectSerializer::load(source/found->projectFile);
            if(!loaded)throw std::runtime_error(loaded.message);
            definition.paths=loaded.project->paths;definition.startupScene=loaded.project->startupScene;
            // Built-in templates use standard paths; no external caches or credentials are copied.
            if(definition.paths!=Project::ProjectPaths{})throw std::runtime_error("Bundled template requires standard project paths");
            std::size_t count=0;std::uintmax_t bytes=0;
            for(const auto& entry:std::filesystem::recursive_directory_iterator(source/"Assets")) {
                if(entry.is_symlink())throw std::runtime_error("Template assets cannot contain symbolic links");
                const auto relative=entry.path().lexically_relative(source);
                const auto target=staging/relative;
                if(entry.is_directory())std::filesystem::create_directories(target);
                else if(entry.is_regular_file()) {
                    bytes+=entry.file_size();if(++count>4096 || bytes>128ULL*1024*1024)throw std::runtime_error("Template exceeds 4096 files / 128 MiB");
                    std::filesystem::create_directories(target.parent_path());std::filesystem::copy_file(entry.path(),target);
                } else throw std::runtime_error("Unsupported template asset entry");
            }
            const auto input=source/"Settings/Input.json";
            if(std::filesystem::exists(input)) {
                if(std::filesystem::is_symlink(input)||std::filesystem::file_size(input)>65536)throw std::runtime_error("Invalid template input settings");
                std::filesystem::copy_file(input,staging/"Settings/Input.json");
            }
        }
        if(!found->exampleDirectory.empty()) {
            const std::string notice="License for original ArcEngine sample content copied by this template only.\n"
                "This does not license your later additions or third-party assets.\n"
                "ModelSample Assets/Models retains its separate CC0 LICENSE.txt.\n\n"+std::string(Core::LicenseText);
            if(!Core::writeNewTextFileAtomic(staging/"Assets/ArcEngineSample.LICENSE.txt",notice,&error))return false;
        }
        if(!Project::ProjectSerializer::saveAtomic(definition,staging/file.filename(),&error))return false;
        candidate.close();
#if defined(_WIN32)
        DWORD failure=ERROR_SUCCESS;
        for(unsigned attempt=0;attempt<8;++attempt) {
            if(MoveFileExW(staging.c_str(),destination.c_str(),MOVEFILE_WRITE_THROUGH)){failure=ERROR_SUCCESS;break;}
            failure=GetLastError();
            if((failure!=ERROR_ACCESS_DENIED && failure!=ERROR_SHARING_VIOLATION && failure!=ERROR_LOCK_VIOLATION)||attempt==7)break;
            Sleep(10*(attempt+1));
        }
        if(failure!=ERROR_SUCCESS)throw std::system_error(static_cast<int>(failure),std::system_category(),"Template directory publication failed; target not replaced");
#else
        if(std::filesystem::exists(destination))throw std::runtime_error("Template destination appeared; not replaced");
        std::filesystem::rename(staging,destination);
#endif
        return service.open(file,&error);
    }catch(const std::exception& e){error=e.what();if(!staging.empty())error+="; retained staging: "+staging.string();return false;}
}
}
