#include <Arc/Export/WindowsExport.h>
#include <Arc/Core/License.h>
#include "ExportPublish.h"
#include <Arc/Export/PeImports.h>
#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/Model.h>
#include <Arc/Assets/Material.h>
#include <Arc/Assets/EnvironmentImage.h>
#include "../ArcAssets/IblStorage.h"
#include <Arc/Renderer/LightingFrame.h>
#include <Arc/Assets/AssetImporter.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/Flipbook.h>
#include <Arc/Assets/AnimationGraph.h>
#include <Arc/Assets/AssetScanner.h>
#include <Arc/Core/AtomicFile.h>
#include <Arc/Core/BuildInfo.h>
#include <Arc/Core/Diagnostics.h>
#include <Arc/AI/AIConfiguration.h>
#include <Arc/Core/Path.h>
#include <Arc/Physics/ScenePhysics.h>
#include <Arc/Project/ProjectSerializer.h>
#include <Arc/Runtime/InputMapping.h>
#include <Arc/Scene/Prefab.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Scripting/ProjectScriptRuntime.h>
#include <Arc/Assets/ScriptComponentAssets.h>
#include <Arc/Scripting/ScriptComponents.h>
#include <Arc/Scripting/LogicGraph.h>
#include <Arc/Scripting/ScriptParameterSchema.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <thread>
#include <chrono>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define NOGDI
#include <Windows.h>
#endif

bool Arc::Export::Detail::publishDirectory(const std::filesystem::path& staging,
    const std::filesystem::path& target, std::string& error)
{
#ifdef _WIN32
    DWORD failure = ERROR_SUCCESS;
    for (unsigned int attempt = 0; attempt < 8; ++attempt)
    {
        if (std::filesystem::exists(target)) { error = "Export target appeared during packaging; not replaced"; return false; }
        if (MoveFileExW(staging.c_str(),target.c_str(),MOVEFILE_WRITE_THROUGH)) { error.clear(); return true; }
        failure = GetLastError();
        if ((failure != ERROR_ACCESS_DENIED && failure != ERROR_SHARING_VIOLATION && failure != ERROR_LOCK_VIOLATION) || attempt == 7) break;
        std::this_thread::sleep_for(std::chrono::milliseconds{25u << std::min(attempt,3u)});
    }
    error = "Unable to publish the export directory (Windows error " + std::to_string(failure) + "; target is never replaced)";
    return false;
#else
    if (std::filesystem::exists(target)) { error = "Export target already exists; not replaced"; return false; }
    std::error_code ec; std::filesystem::rename(staging,target,ec);
    if (ec) { error = "Unable to publish the export directory"; return false; }
    error.clear(); return true;
#endif
}

namespace Arc::Export
{
namespace
{
using Json = nlohmann::json;
std::string utf8(const std::filesystem::path& path)
{
    const auto text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}
std::string lower(std::string text)
{
    std::transform(text.begin(),text.end(),text.begin(),[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}
bool within(const std::filesystem::path& root, const std::filesystem::path& path)
{
    const auto relative = path.lexically_relative(root);
    return !relative.empty() && !relative.is_absolute() && *relative.begin() != "..";
}
bool safeRelative(const std::filesystem::path& path)
{
    const auto text = utf8(path);
    return Project::isSafeProjectRelativePath(path) && text.find(':') == std::string::npos
        && text.find('\\') == std::string::npos;
}
bool systemDll(const std::string& name)
{
    if (name.starts_with("api-ms-win-") || name.starts_with("ext-ms-win-")) return true;
    static const std::set<std::string> names{
        "kernel32.dll","kernelbase.dll","user32.dll","gdi32.dll","advapi32.dll","ntdll.dll",
        "ole32.dll","oleaut32.dll","shell32.dll","shlwapi.dll","comdlg32.dll","comctl32.dll",
        "imm32.dll","version.dll","winmm.dll","wintrust.dll","crypt32.dll","bcrypt.dll",
        "ws2_32.dll","iphlpapi.dll","setupapi.dll","cfgmgr32.dll","hid.dll","userenv.dll",
        "secur32.dll","psapi.dll","dwmapi.dll","dbghelp.dll","d3d11.dll","dxgi.dll",
        "d3dcompiler_47.dll","dinput8.dll","dsound.dll","opengl32.dll","glu32.dll","msimg32.dll",
        "wtsapi32.dll","powrprof.dll","profapi.dll","avrt.dll","propsys.dll","mmdevapi.dll",
        "ucrtbase.dll","msvcrt.dll","rpcrt4.dll","normaliz.dll","winhttp.dll","wininet.dll",
        "mswsock.dll","winspool.drv","dnsapi.dll","netapi32.dll"
    };
    return names.contains(name);
}
bool debugDll(const std::string& name)
{
    return name == "ucrtbased.dll" || name == "msvcp140d.dll" || name == "vcruntime140d.dll"
        || name == "vcruntime140_1d.dll" || name == "fmtd.dll" || name == "spdlogd.dll"
        || name == "box2dd.dll" || name.starts_with("qt6");
}
Json readJson(const std::filesystem::path& path, std::uintmax_t maximum)
{
    if (std::filesystem::file_size(path) > maximum) throw std::runtime_error("JSON file too large: " + utf8(path));
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Cannot read " + utf8(path));
    return Json::parse(input);
}
}

WindowsExportOptions defaultWindowsExportOptions(const std::filesystem::path& runtimeDirectory)
{
    // Installed editors carry these files with the Player. Development builds
    // can continue using the compiler/vcpkg locations recorded by CMake.
    const auto notices = runtimeDirectory / "ThirdPartyNotices";
    if (std::filesystem::exists(runtimeDirectory / "qt.conf") || std::filesystem::exists(notices))
        return {runtimeDirectory, runtimeDirectory, notices, {}};
    return {runtimeDirectory,
        std::filesystem::is_regular_file(runtimeDirectory / "msvcp140.dll")
            ? runtimeDirectory : Core::pathFromUtf8(ARC_WINDOWS_REDIST_DIRECTORY),
        std::filesystem::is_directory(notices)
            ? notices : Core::pathFromUtf8(ARC_WINDOWS_NOTICES_DIRECTORY), {}};
}

bool planWindowsExport(const Project::ProjectContext& project, const WindowsExportOptions& options,
    const std::filesystem::path& output, WindowsExportPlan& plan, std::string& error)
{
    try
    {
        auto require = [](bool condition, const std::string& message) {
            if (!condition) throw std::runtime_error(message);
        };
        require(!output.empty() && !output.filename().empty(), "Choose a new export directory");
        const auto destination = std::filesystem::weakly_canonical(std::filesystem::absolute(output));
        require(!std::filesystem::exists(destination), "Export target already exists; choose a new directory (nothing is deleted)");
        const auto sourceRoot = std::filesystem::canonical(project.root());
        const auto assetsRoot = std::filesystem::canonical(project.assetsPath());
        const auto scriptsRoot = std::filesystem::weakly_canonical(project.scriptsPath());
        const auto scenesRoot = std::filesystem::weakly_canonical(project.scenesPath());
        const auto runtimeRoot = std::filesystem::canonical(options.runtimeDirectory);
        const auto redistRoot = std::filesystem::canonical(options.redistributableDirectory);
        require(std::filesystem::is_directory(options.noticesDirectory),"Missing ThirdPartyNotices directory");
        if (std::filesystem::exists(runtimeRoot / "qt.conf") && options.runtimeDirectory == options.redistributableDirectory) {
            require(std::filesystem::is_regular_file(runtimeRoot/"msvcp140.dll"),"Missing bundled msvcp140.dll");
            require(std::filesystem::is_regular_file(options.noticesDirectory/"sdl3/copyright"),"Missing bundled sdl3/copyright");
        }
        const auto noticesRoot = std::filesystem::canonical(options.noticesDirectory);
        require(within(sourceRoot,assetsRoot), "Assets must remain inside the current project");
        require(within(assetsRoot,scriptsRoot) && within(assetsRoot,scenesRoot), "Scene and script directories must remain below Assets");
        for (const auto& root : {assetsRoot,runtimeRoot,redistRoot,noticesRoot,
            std::filesystem::weakly_canonical(project.settingsPath()), std::filesystem::weakly_canonical(sourceRoot/".arc")})
            require(!within(root,destination) && !within(destination,root), "Export target overlaps a source/runtime/settings directory");

        WindowsExportPlan candidate;
        candidate.outputDirectory = destination;
        candidate.project = project.definition();
        candidate.projectSession=project.sessionId();
        if (options.startupScene) candidate.project.startupScene = options.startupScene;
        require(candidate.project.startupScene.has_value(), "Set a startup scene before exporting");
        candidate.project.paths = {};
        candidate.project.paths.scripts = std::filesystem::path("Assets") / scriptsRoot.lexically_relative(assetsRoot);
        candidate.project.paths.scenes = std::filesystem::path("Assets") / scenesRoot.lexically_relative(assetsRoot);
        std::map<Core::Uuid,std::string> textureHashes;
        std::set<std::string> destinations{"game.runtime.json","export-manifest.json","readme.txt","project/game.arcproj"};
        auto add = [&](const std::filesystem::path& source, const std::filesystem::path& relative) {
            require(safeRelative(relative), "Invalid package-relative path");
            require(!std::filesystem::is_symlink(std::filesystem::symlink_status(source)), "Symbolic-link files cannot be exported: " + utf8(source));
            const auto resolved = std::filesystem::canonical(source);
            require(std::filesystem::is_regular_file(resolved), "Export source is not a file: " + utf8(source));
            const auto size = std::filesystem::file_size(resolved);
            require(size <= 512ULL*1024*1024, "Export source exceeds 512 MiB: " + utf8(source));
            require(candidate.files.size() < 100000 && candidate.totalBytes + size <= 8ULL*1024*1024*1024,
                "Export exceeds the initial file/size limits (100000 files / 8 GiB)");
            require(destinations.emplace(lower(utf8(relative))).second, "Package path collision: " + utf8(relative));
            const auto hash = Assets::AssetCache::hashFile(resolved,&error);
            require(hash.has_value(), error);
            candidate.files.push_back({resolved,relative,*hash,size});
            candidate.totalBytes += size;
        };

        // Notices are not imported assets; preserve explicitly named licenses without
        // copying arbitrary project documents, caches or configuration.
        const auto isNotice=[](const std::filesystem::path& path) {
            const auto name=lower(utf8(path.filename()));
            return name=="license"||name=="license.txt"||name=="license.md"
                ||name=="copying"||name=="copying.txt"||name=="copying.md"
                ||name=="notice"||name=="notice.txt"||name=="notice.md"
                ||name.ends_with(".license.txt")||name.ends_with(".notice.txt");
        };
        std::size_t noticeFiles=0;std::uintmax_t noticeBytes=0;
        const auto addNotice=[&](const std::filesystem::path& path,const std::filesystem::path& relative) {
            require(within(sourceRoot,std::filesystem::canonical(path)),"Project notice escapes its project");
            const auto size=std::filesystem::file_size(path);noticeBytes+=size;
            require(++noticeFiles<=256&&size<=1024*1024&&noticeBytes<=4*1024*1024,"Project notices exceed 256 files / 1 MiB each / 4 MiB total");
            if(!destinations.contains(lower(utf8(relative))))add(path,relative);
        };
        for(const auto& entry:std::filesystem::directory_iterator(sourceRoot))
            if(entry.is_regular_file()&&isNotice(entry.path()))addNotice(entry.path(),std::filesystem::path("project")/entry.path().filename());
        for(const auto& entry:std::filesystem::recursive_directory_iterator(assetsRoot))
            if(entry.is_regular_file()&&isNotice(entry.path()))addNotice(entry.path(),std::filesystem::path("project/Assets")/entry.path().lexically_relative(assetsRoot));

        const auto runtimeManifest = runtimeRoot / "ArcPlayer.runtime.json";
        const auto runtime = readJson(runtimeManifest,4096);
        require(runtime.is_object() && runtime.contains("formatVersion") && runtime.at("formatVersion").is_number_integer()
            && runtime.at("formatVersion") == 1
            && runtime.value("configuration","") == "Release" && runtime.value("architecture","") == "x64"
            && runtime.value("engineVersion","") == Core::version() && runtime.value("subsystem","") == "windows",
            "Build the current Release ArcPlayer in windows-vcpkg before exporting");
        const auto playerHash = Assets::AssetCache::hashFile(runtimeRoot/"ArcPlayer.exe",&error);
        require(playerHash && *playerHash == runtime.value("playerSha256",""), "Release Player does not match its build manifest; rebuild ArcPlayer");
        add(runtimeRoot/"ArcPlayer.exe","ArcPlayer.exe");
        add(runtimeManifest,"ArcPlayer.runtime.json");
        std::map<std::string,std::filesystem::path> available;
        for (const auto& root : {runtimeRoot,redistRoot})
            for (const auto& entry : std::filesystem::directory_iterator(root))
                if (entry.is_regular_file() && lower(utf8(entry.path().extension())) == ".dll")
                    available[lower(utf8(entry.path().filename()))] = entry.path();
        std::vector<std::filesystem::path> queue{runtimeRoot/"ArcPlayer.exe"};
        std::set<std::string> copied, system;
        for (std::size_t index=0; index<queue.size(); ++index)
        {
            std::vector<std::string> imports;
            require(readPeImports(queue[index],imports,error),error);
            for (const auto& name : imports)
            {
                require(!debugDll(name), "Debug/editor runtime cannot be distributed: " + name);
                if (systemDll(name)) { system.emplace(name); continue; }
                if (!copied.emplace(name).second) continue;
                const auto found = available.find(name);
                require(found != available.end(), "Missing runtime DLL: " + name);
                add(found->second,found->second.filename());
                queue.push_back(found->second);
            }
        }
        candidate.systemDlls.assign(system.begin(),system.end());
        for (const auto* shader : {"vs_triangle.bin","fs_triangle.bin","vs_sprite.bin","fs_sprite.bin","vs_mesh.bin","fs_mesh.bin"})
            add(runtimeRoot/"shaders"/shader,std::filesystem::path("shaders")/shader);
        for(const auto* shader:{"vs_skinned_mesh.bin","fs_skinned_mesh.bin"})
            if(std::filesystem::is_regular_file(runtimeRoot/"shaders"/shader))add(runtimeRoot/"shaders"/shader,std::filesystem::path("shaders")/shader);

        Assets::AssetRegistry assets;
        std::vector<Assets::AssetRecord> records;
        for (auto iterator=std::filesystem::recursive_directory_iterator(assetsRoot);
            iterator!=std::filesystem::recursive_directory_iterator(); ++iterator)
        {
            const auto entry = *iterator;
            require(!entry.is_symlink(), "Assets must not contain symbolic links: " + utf8(entry.path()));
            if (entry.is_directory())
            {
                const auto name = lower(utf8(entry.path().filename()));
                if (name.starts_with('.') || name == "library" || name == "cache") iterator.disable_recursion_pending();
                continue;
            }
            if (!entry.is_regular_file()) continue;
            const auto type = Assets::AssetScanner::assetTypeForPath(entry.path());
            if (!type) continue;
            require(within(assetsRoot,std::filesystem::canonical(entry.path())), "Asset escapes project root");
            const auto metaPath = Assets::AssetMetadataSerializer::metaPathFor(entry.path());
            const auto meta = Assets::AssetMetadataSerializer::load(metaPath);
            require(meta && meta.metadata->type == *type, "Missing or invalid .meta: " + utf8(entry.path()));
            const auto relative = entry.path().lexically_relative(assetsRoot);
            require(assets.registerAsset(*meta.metadata,relative), "Duplicate asset UUID/path: " + utf8(relative));
            add(entry.path(),std::filesystem::path("project/Assets")/relative);
            if (*type==Assets::AssetType::Texture)
                textureHashes.emplace(meta.metadata->id,candidate.files.back().sha256);
            auto relativeMeta = relative;
            relativeMeta += ".meta";
            if(*type!=Assets::AssetType::Model)add(metaPath,std::filesystem::path("project/Assets")/relativeMeta);
        }
        require(assets.isValidReference(*candidate.project.startupScene,Assets::AssetType::Scene), "Startup scene is not a registered scene asset");
        records = assets.records();
        const auto importers = Assets::AssetImporterRegistry::createDefaults();
        std::map<Core::Uuid,std::vector<Scripting::ScriptParameterDeclaration>> schemas;
        std::map<Core::Uuid,Scripting::ScriptParameterSchemaResult> componentSchemas;
        auto module = [&](std::string_view name, Scripting::ScriptSource& source, std::string& message) {
            return Scripting::loadProjectScriptModule(assetsRoot,scriptsRoot,assets,name,source,message);
        };
        Json modelCatalog={{"version",1},{"models",Json::object()}};
        std::map<Core::Uuid, Assets::AnimationGraphAsset> animationGraphs;
        std::map<Core::Uuid, std::shared_ptr<const Assets::ModelAsset>> animationModels;
        for (const auto& asset : records)
        {
            const auto path = assetsRoot/asset.relativePath;
            const auto* importer = importers.find(asset.importer,asset.importerVersion,asset.type);
            require(importer != nullptr, "Unsupported asset importer: " + utf8(asset.relativePath));
            Assets::AssetMetadata metadata{1,asset.id,asset.type,asset.importer,asset.importerVersion,asset.importSettings};
            const auto result = importer->import({path,metadata,assetsRoot});
            require(result.succeeded, "Invalid asset: " + utf8(asset.relativePath)
                + (result.diagnostics.empty() ? "" : " - " + result.diagnostics.front().message));
            if (asset.type == Assets::AssetType::AnimationGraph) {
                auto graph = Assets::parseAnimationGraph(*result.artifact, error);
                require(graph.has_value(), "Invalid animation graph: " + error);
                animationGraphs.emplace(asset.id, std::move(*graph));
            }
            if(asset.type==Assets::AssetType::Model) {
                require(result.artifact&&result.updatedSettings,"Model importer did not produce a package artifact");
                if(result.modelAsset&&!result.modelAsset->skinnedMeshes.empty())
                    for(const auto* shader:{"vs_skinned_mesh.bin","fs_skinned_mesh.bin"})require(std::filesystem::is_regular_file(runtimeRoot/"shaders"/shader),"Skinned model export requires skinning shader binaries");
                if (result.modelAsset && !result.modelAsset->animations.empty() && !result.modelAsset->skeletons.empty()) {
                    auto skeletonData = std::make_shared<Assets::ModelAsset>();
                    skeletonData->id = result.modelAsset->id;
                    skeletonData->skeletons = result.modelAsset->skeletons;
                    skeletonData->animations = result.modelAsset->animations;
                    animationModels.emplace(asset.id, std::move(skeletonData));
                }
                metadata.importSettings=*result.updatedSettings;require(assets.updateMetadata(metadata),"Invalid model metadata");
                std::string meta;require(Assets::AssetMetadataSerializer::serialize(metadata,meta,&error),error);
                auto metaRelative=std::filesystem::path("project/Assets")/asset.relativePath;metaRelative+=".meta";
                candidate.generatedFiles.emplace(metaRelative,std::move(meta));
                auto cacheRelative=std::filesystem::path("RuntimeModels")/(asset.id.toString()+".json");
                candidate.generatedFiles.emplace(std::filesystem::path("project")/cacheRelative,*result.artifact);
                modelCatalog["models"][asset.id.toString()]=utf8(cacheRelative);
                for(const auto& [name,hash]:result.sourceFiles) {
                    auto relative=Core::pathFromUtf8(name);auto source=assetsRoot/relative;
                    const auto actual=Assets::AssetCache::hashFile(source);require(actual&&*actual==hash,"Model input changed while planning export");
                    const auto target=std::filesystem::path("project/Assets")/relative;
                    if(!destinations.contains(lower(utf8(target))))add(source,target);
                }
            }
            if (asset.type == Assets::AssetType::Script)
            {
                require(within(scriptsRoot,path) && std::filesystem::file_size(path) <= 4*1024*1024,
                    "Scripts must remain below the configured Scripts directory and at most 4 MiB");
                std::ifstream input(path,std::ios::binary);
                std::string source(std::istreambuf_iterator<char>{input},{});
                if(source.starts_with(Scripting::LogicGraphSourceMarker)) {
                    const auto graph=Scripting::compileLogicGraph(Scripting::logicGraphDocument(source));
                    require(static_cast<bool>(graph),utf8(asset.relativePath)+": "+graph.error);
                    source=graph.source;
                }
                const auto schema = Scripting::parseScriptParameterSchema(source,utf8(asset.relativePath),module);
                require(static_cast<bool>(schema), utf8(asset.relativePath)+": "+schema.error);
                schemas.emplace(asset.id,schema.declarations);componentSchemas.emplace(asset.id,schema);
            }
        }
        if(!modelCatalog["models"].empty())candidate.generatedFiles.emplace("project/RuntimeModels/catalog.json",modelCatalog.dump());
        for(const auto& [path,text]:candidate.generatedFiles) {
            require(safeRelative(path)&&destinations.emplace(lower(utf8(path))).second,"Generated model package path collision");
            require(text.size()<=512ULL*1024*1024,"Model artifact exceeds package budget");candidate.totalBytes+=text.size();
        }
        require(candidate.totalBytes<=8ULL*1024*1024*1024&&candidate.files.size()+candidate.generatedFiles.size()<=100000,"Export exceeds package size/file budget");
        std::set<Core::Uuid> resourceIds;
        for(const auto& record:assets.records())resourceIds.insert(record.id);
        for(const auto* model:assets.findByType(Assets::AssetType::Model))for(const auto& [key,value]:model->importSettings)if(key.starts_with("model.id/")) {
            auto live=model->importSettings.find("model.live/"+key.substr(9));
            if(live==model->importSettings.end()||!std::get_if<bool>(&live->second)||!std::get<bool>(live->second))continue;
            const auto* text=std::get_if<std::string>(&value);auto id=text?Core::Uuid::parse(*text):std::nullopt;
            require(id&&resourceIds.emplace(*id).second,"Conflicting model subresource UUID in export");
        }
        std::map<Core::Uuid, Assets::AnimationGraphInputs> animationInputs;
        for (const auto& [id, graph] : animationGraphs) {
            Assets::AnimationGraphInputs input;
            if (graph.skeleton.isValid()) {
                const auto model = animationModels.find(graph.source);
                require(model != animationModels.end(), "Animation graph references a missing skeletal model");
                input.model = model->second;
            } else {
                const auto* source = assets.find(graph.source);
                require(source && source->type == Assets::AssetType::Flipbook, "Animation graph references a missing Flipbook");
                auto flipbook = Assets::loadFlipbook(assetsRoot / source->relativePath, error);
                require(flipbook.has_value(), "Cannot load graph Flipbook: " + error);
                for (const auto& clip : flipbook->clips)
                    for (const auto& frame : clip.frames)
                        require(assets.isValidReference(frame.texture, Assets::AssetType::Texture), "Missing graph frame texture");
                input.flipbook = std::make_shared<const Animation::Flipbook>(std::move(*flipbook));
            }
            const bool valid = Assets::validateAnimatorGraphBinding(graph, input, {}, error);
            require(valid, "Animation graph has invalid dependencies: " + error);
            animationInputs.emplace(id, std::move(input));
        }
        const auto assetType = [](Scripting::ScriptParameterAssetType type) {
            using T = Scripting::ScriptParameterAssetType;
            switch (type) {
            case T::Texture:return Assets::AssetType::Texture; case T::Audio:return Assets::AssetType::Audio;
            case T::Font:return Assets::AssetType::Font; case T::Script:return Assets::AssetType::Script;
            case T::Scene:return Assets::AssetType::Scene; case T::Prefab:return Assets::AssetType::Prefab;
            default:return Assets::AssetType::Unknown;
            }
        };
        std::vector<std::string> definitionErrors;
        const auto dataCatalog=Scripting::loadScriptComponentCatalog(assetsRoot,assets,definitionErrors);
        require(definitionErrors.empty(),definitionErrors.empty()?"":"Invalid component definition: "+definitionErrors.front());
        std::set<Core::Uuid> validatedPanoramas;
        std::set<Core::Uuid> preparedIbl;
        const auto checkScene = [&](Scene::Scene& scene) {
            require(scene.entityCount() <= 10000,"Runtime scene entity limit exceeded");
            require(Rendering::captureLighting(scene,error).has_value(),error);
            const auto resources=Assets::resolveSceneMaterials(scene,assetsRoot,assets,error);
            require(resources.has_value(),error);
            const auto& env=scene.environmentSettings();
            // Even inactive drafts can become the active source through Lua.
            for (auto id:{env.sky.texture,env.ibl.texture}) {
                if (!id.isValid() || !preparedIbl.insert(id).second) continue;
                const auto* record=assets.find(id);
                require(record && textureHashes.contains(id),"Missing IBL texture");
                const auto path=std::filesystem::canonical(assetsRoot/record->relativePath);
                require(within(assetsRoot,path),"Environment texture outside project");
                const auto image=Assets::IblStorage::panorama(path);
                const auto& hash=textureHashes.at(id);
                require(Assets::AssetCache::hashFile(path)==hash,"IBL source changed during export");
                require(within(sourceRoot,std::filesystem::weakly_canonical(project.cachePath())),
                        "IBL cache must remain in project");
                auto artifact=Assets::IblStorage::prepareExport(*record,hash,project.cachePath(),
                    image.width,image.height,image.rgba);
                const auto target=std::filesystem::path("project")/Assets::IblStorage::packagePath(id);
                require(destinations.insert(lower(utf8(target))).second,"IBL artifact path collision");
                candidate.totalBytes+=artifact.size();
                require(!artifact.empty() && candidate.totalBytes<=8ULL*1024*1024*1024 &&
                        candidate.files.size()+candidate.generatedFiles.size()<100000,"IBL export budget exceeded");
                candidate.generatedFiles.emplace(target,std::move(artifact));
                validatedPanoramas.insert(id);
            }
            for (auto id:resources->textures) {
                const auto* record=assets.find(id);
                if (!record || !Assets::isEnvironmentImage(record->relativePath) || !validatedPanoramas.insert(id).second) continue;
                const auto path=std::filesystem::canonical(assetsRoot/record->relativePath);
                require(within(assetsRoot,path),"Environment texture outside project");
                Assets::EnvironmentImage image;
                const bool decoded=Assets::loadEnvironmentImage(path,image,error);
                require(decoded,error);
            }
            require(Physics::ScenePhysics::preflight(scene,error,Assets::collisionMeshProvider(assetsRoot,project.cachePath(),sourceRoot,assets)),error);
            const auto used=Physics::ScenePhysics::usedWorlds(scene);
            for(const auto& name:{used.box2D?"Box2D":"",used.jolt?"Jolt":""})
                if(*name&&std::find(candidate.physicsWorlds.begin(),candidate.physicsWorlds.end(),name)==candidate.physicsWorlds.end())candidate.physicsWorlds.push_back(name);
            for (auto entity : scene.entities())
            {
                if(scene.hasComponent<Scene::MeshRendererComponent>(entity)) {
                    const auto& mesh=scene.getComponent<Scene::MeshRendererComponent>(entity);
                    require(!mesh.meshAsset.isValid()||assets.isValidReference(mesh.meshAsset,Assets::AssetType::Mesh),"Missing scene mesh reference");
                    for(auto id:mesh.materials)require(!id.isValid()||assets.isValidReference(id,Assets::AssetType::Material),"Missing scene material reference");
                }
                if (scene.hasComponent<Scene::AnimatorComponent>(entity)) {
                    const auto& binding = scene.getComponent<Scene::AnimatorComponent>(entity);
                    if (binding.animationAsset.isValid()) {
                        const auto* record = assets.find(binding.animationAsset);
                        require(record != nullptr, "Missing Animator asset reference");
                        const auto graph = animationGraphs.find(binding.animationAsset);
                        const auto* definition = graph == animationGraphs.end() ? nullptr : &graph->second;
                        const bool target = Assets::validateAnimatorTarget(scene, entity, record->type, definition, error);
                        require(target, error);
                        if (definition) {
                            const bool valid = Assets::validateAnimatorGraphBinding(*definition,
                                animationInputs.at(binding.animationAsset), binding, error);
                            require(valid, "Invalid Animator graph binding: " + error);
                        } else {
                            const auto asset = Assets::loadFlipbook(assetsRoot / record->relativePath, error);
                            require(asset && std::size_t(binding.initialState) < asset->clips.size(), "Invalid initial animation state");
                            for (const auto& clip : asset->clips)
                                for (const auto& frame : clip.frames)
                                    require(assets.isValidReference(frame.texture, Assets::AssetType::Texture), "Missing animation frame texture");
                        }
                    }
                }
                if (scene.hasComponent<Scene::SpriteComponent>(entity))
                {
                    const auto id = scene.getComponent<Scene::SpriteComponent>(entity).textureAsset;
                    require(!id.isValid() || assets.isValidReference(id,Assets::AssetType::Texture),"Missing scene texture reference");
                }
                if (!scene.hasComponent<Scene::ScriptComponent>(entity)) continue;
                for(auto* script:scene.getComponent<Scene::ScriptComponent>(entity).instances())if(const auto found=componentSchemas.find(script->scriptAsset);found!=componentSchemas.end())require(Scripting::prepareScriptComponent(*script,found->second,error),error);
                require(dataCatalog.validate(scene,entity,error),error);
                for(auto id:Assets::scriptComponentDependencies(scene.getComponent<Scene::ScriptComponent>(entity)))require(resourceIds.contains(id),"Missing script component resource reference");
                for(const auto* item:scene.getComponent<Scene::ScriptComponent>(entity).instances()) {
                const auto& component = *item;
                if (!component.scriptAsset.isValid()) continue;
                const auto found = schemas.find(component.scriptAsset);
                require(found != schemas.end(),"Missing scene script reference");
                for (const auto& declaration : found->second)
                {
                    const auto value = component.parameters.find(declaration.name);
                    const auto& effective = value != component.parameters.end()
                        && Scripting::isValidScriptParameterValue(declaration,value->second) ? value->second : declaration.defaultValue;
                    if (const auto* id = std::get_if<Core::Uuid>(&effective); id && id->isValid())
                        require(assets.isValidReference(*id,assetType(declaration.assetType)),"Missing script asset parameter reference: "+declaration.name);
                }
                }
            }
        };
        for (const auto& asset : records)
        {
            if (asset.type == Assets::AssetType::Scene)
            {
                auto loaded = Scene::SceneSerializer::load(assetsRoot/asset.relativePath);
                require(static_cast<bool>(loaded),loaded.message);
                checkScene(*loaded.scene);
            }
            if (asset.type == Assets::AssetType::Prefab)
            {
                auto prefab = Scene::PrefabSerializer::load(assetsRoot/asset.relativePath,error);
                require(prefab.has_value(),error); checkScene(prefab->scene);
            }
        }
        const auto inputPath = std::filesystem::weakly_canonical(project.settingsPath()/"Input.json");
        require(within(sourceRoot,inputPath),"Input settings escape this project");
        Runtime::InputMapping mapping;
        require(mapping.load(inputPath,error),error);
        if (std::filesystem::exists(project.settingsPath()/"Input.json"))
        {
            const auto path = std::filesystem::canonical(project.settingsPath()/"Input.json");
            require(within(sourceRoot,path),"Input settings escape this project");
            add(path,"project/Settings/Input.json");
        }
        const auto aiSettings = project.settingsPath()/"AI.json";
        if (std::filesystem::exists(aiSettings))
        {
            const auto path = std::filesystem::canonical(aiSettings);
            require(within(sourceRoot,path),"AI settings escape this project");
            require(std::filesystem::file_size(path)<=65536,"AI settings exceed the supported size");
            std::ifstream input(path,std::ios::binary);
            const std::string text(std::istreambuf_iterator<char>{input},{});
            AI::AIConfiguration configuration; AI::AIError aiError;
            require(input.good() && AI::parseConfiguration(text,configuration,aiError),"AI settings must contain valid configuration and credential references only");
            add(path,"project/Settings/AI.json");
        }
        std::size_t noticeCount = 0;
        for (const auto& directory : std::filesystem::directory_iterator(noticesRoot))
            if (directory.is_directory() && std::filesystem::is_regular_file(directory.path()/"copyright"))
            {
                const auto source = std::filesystem::canonical(directory.path()/"copyright");
                require(within(noticesRoot,source),"Dependency notice escapes its source directory");
                add(source,std::filesystem::path("ThirdPartyNotices")/std::filesystem::path(utf8(directory.path().filename())+".txt"));
                ++noticeCount;
            }
        require(noticeCount > 0,"Installed dependency copyright files are missing");
        std::ranges::sort(candidate.files,{},[](const ExportFile& file) { return utf8(file.relativePath); });
        plan = std::move(candidate); error.clear(); return true;
    }
    catch (const std::exception& exception) {
        error = exception.what();
        Core::reportDiagnosticFailure(Core::DiagnosticSystem::Export,Core::DiagnosticCode::ExportRejected,
            {project.definition().projectId,project.sessionId(),{},0},error,Core::DiagnosticDisposition::Rejected,{},Core::DiagnosticStage::Prepare);
        return false;
    }
}

bool writeWindowsExport(const WindowsExportPlan& plan, std::string& error)
{
    std::filesystem::path staging;
    try
    {
        if (plan.outputDirectory.empty() || plan.files.empty() || !Project::isValidProjectDefinition(plan.project)
            || !plan.project.startupScene || std::filesystem::exists(plan.outputDirectory))
            throw std::runtime_error("Invalid export plan or target already exists");
        std::set<std::string> paths{"game.runtime.json","export-manifest.json","readme.txt","project/game.arcproj"};
        for (const auto& file : plan.files)
        {
            if (!safeRelative(file.relativePath) || !paths.emplace(lower(utf8(file.relativePath))).second)
                throw std::runtime_error("Invalid/colliding package path");
            const auto hash = Assets::AssetCache::hashFile(file.source,&error);
            if (!hash || *hash != file.sha256) throw std::runtime_error("Source changed since export planning: "+utf8(file.source));
        }
        const auto parent = Core::nativeFilePath(std::filesystem::weakly_canonical(plan.outputDirectory.parent_path()));
        std::filesystem::create_directories(parent);
        auto stagingName = plan.outputDirectory.filename();
        stagingName += ".partial-";
        stagingName += Core::Uuid::generate().toString();
        staging = Core::nativeFilePath(parent / stagingName);
        if (staging.parent_path() != parent || std::filesystem::exists(staging)) throw std::runtime_error("Invalid export staging path");
        std::filesystem::create_directory(staging);
        Json files = Json::array();
        for (const auto& file : plan.files)
        {
            const auto target = Core::nativeFilePath(staging/file.relativePath);
            std::filesystem::create_directories(target.parent_path());
            std::filesystem::copy_file(file.source,target);
            const auto hash = Assets::AssetCache::hashFile(target,&error);
            if (!hash || *hash != file.sha256) throw std::runtime_error("Copied export file failed integrity check");
            files.push_back({{"path",utf8(file.relativePath)},{"bytes",file.bytes},{"sha256",*hash}});
        }
        auto generated = [&](const std::filesystem::path& relative, const std::string& text) {
            if(!safeRelative(relative))throw std::runtime_error("Unsafe generated package path");
            const auto target = Core::nativeFilePath(staging/relative);
            if(std::filesystem::exists(target))throw std::runtime_error("Generated package file collision");
            std::filesystem::create_directories(target.parent_path());
            if (!Core::writeTextFileAtomic(target,text,&error)) throw std::runtime_error(error);
            const auto hash = Assets::AssetCache::hashFile(target,&error);
            if (!hash) throw std::runtime_error(error);
            files.push_back({{"path",utf8(relative)},{"bytes",text.size()},{"sha256",*hash}});
        };
        for(const auto& [path,text]:plan.generatedFiles)generated(path,text);
        generated("ThirdPartyNotices/ArcEngine-MIT.txt",std::string(Core::LicenseText));
        if (std::any_of(plan.files.begin(),plan.files.end(),[](const auto& file) { return file.relativePath.generic_string()=="project/Settings/AI.json"; }))
            generated("AI Provider Sample.cmd","@echo off\r\n\"%~dp0ArcPlayer.exe\" --ai-provider-sample\r\n");
        std::string project;
        if (!Project::ProjectSerializer::serialize(plan.project,project,&error)) throw std::runtime_error(error);
        generated("project/Game.arcproj",project);
        generated("game.runtime.json",Json{{"formatVersion",1},{"project","project/Game.arcproj"}}.dump(2)+"\n");
        generated("README.txt","Windows x64 / Direct3D 11 portable game\n\nLaunch ArcPlayer.exe. No editor, CMake or vcpkg is needed.\n"
            "Player launches without a console. The latest run log is Logs/Player.log next to the executable.\n"
            "Keep this directory writable for project/.arc/Saves. Runtime project paths resolve next to the executable.\n"
            "All recognized project assets are included because Lua may load scenes/prefabs dynamically.\n"
            "Development caches, autosaves, saved progress, editor settings and debugging symbols are excluded.\n"
            "ThirdPartyNotices contains the installed dependency notice set (including libraries not used by this Player).\n"
            "MSVC runtime DLLs come from the compiler's installed x64 redistributable directory.\n"
            "ArcEngine runtime is MIT licensed; see ThirdPartyNotices/ArcEngine-MIT.txt.\n"
            "Project LICENSE/NOTICE files and named asset notices retain their original terms.\n"
            "No license is assigned here to your own game content.\n");
        const Json manifest{{"formatVersion",1},{"platform","windows-x64"},{"configuration","Release"},
            {"engineVersion",Core::version()},{"projectUuid",plan.project.projectId.toString()},
            {"startupScene",plan.project.startupScene->toString()},{"files",files},{"systemDlls",plan.systemDlls},
            {"physicsContractVersion",1},{"physicsWorlds",plan.physicsWorlds},{"physicsBackendsAvailable",{"Box2D","Jolt"}}};
        if (!Core::writeTextFileAtomic(staging/"export-manifest.json",manifest.dump(2)+"\n",&error))
            throw std::runtime_error(error);
        if (std::filesystem::exists(plan.outputDirectory)) throw std::runtime_error("Export target appeared during packaging; not replaced");
        if(!validateWindowsPackage(staging,error))throw std::runtime_error(error);
        if (!Detail::publishDirectory(staging,Core::nativeFilePath(plan.outputDirectory),error)) throw std::runtime_error(error);
        try{Core::diagnostics().resolve({plan.project.projectId,plan.projectSession,{},0},Core::DiagnosticSystem::Export);}catch(...){}
        error.clear(); return true;
    }
    catch (const std::exception& exception)
    {
        error = exception.what();
        if (!staging.empty() && std::filesystem::exists(staging)) error += "; incomplete files retained at "+utf8(staging);
        Core::reportDiagnosticFailure(Core::DiagnosticSystem::Export,Core::DiagnosticCode::ExportRejected,
            {plan.project.projectId,plan.projectSession,{},0},error,Core::DiagnosticDisposition::Rejected,{},Core::DiagnosticStage::Apply);
        return false;
    }
}
}

#include "PackageAudit.inl"
