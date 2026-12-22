#include <Arc/Assets/AssetFileOperations.h>
#include <Arc/Assets/Model.h>
#include <Arc/Assets/AssetCache.h>
#include <Arc/Core/AtomicFile.h>
#include <fstream>
#include <tuple>

#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/AssetScanner.h>

#include <system_error>
#include <utility>
#include <set>
#include <map>
#include <algorithm>
#include <cwctype>

namespace Arc::Assets
{
namespace
{
AssetFileOperationResult failure(
    const AssetFileOperationError error,
    std::string message,
    std::vector<Core::Uuid> dependents = {})
{
    return {error, std::move(message), std::move(dependents)};
}

std::optional<std::filesystem::path> normalizeRelative(
    const std::filesystem::path& path)
{
    if (path.empty() || path.is_absolute() || path.has_root_name()
        || path.has_root_directory())
    {
        return std::nullopt;
    }
    const std::filesystem::path normalized = path.lexically_normal();
    if (normalized.empty() || normalized == ".")
        return std::nullopt;
    for (const auto& part : normalized)
    {
        if (part == "..")
            return std::nullopt;
    }
    return normalized;
}

bool visibleImportPath(const std::filesystem::path& path)
{
    for(const auto& part:path.parent_path()) {
        auto name=part.wstring();
        std::transform(name.begin(),name.end(),name.begin(),[](wchar_t c){return std::towlower(c);});
        if(name==L".")continue;
        if(name.starts_with(L'.')||name==L"library"||name==L"cache"||name.find(L':')!=std::wstring::npos)return false;
    }
    const auto name=path.filename().wstring();
    return !name.empty()&&!name.starts_with(L'~')&&name.find(L':')==std::wstring::npos;
}

std::wstring importPathKey(const std::filesystem::path& path)
{
    auto name=path.generic_wstring();
    std::transform(name.begin(),name.end(),name.begin(),[](wchar_t c){return std::towlower(c);});
    return name;
}

bool excludedImportEntry(const std::filesystem::path& path,bool directory)
{
    const auto name=importPathKey(path.filename());
    if(name.starts_with(L'.')||name.starts_with(L'~'))return true;
    if(directory)return name==L"library"||name==L"cache"||name==L"temp"||name==L"tmp"
        ||name==L"build"||name==L"bin"||name==L"obj"||name==L"logs"||name==L"cmakefiles";
    return importPathKey(path.extension())==L".meta"||importPathKey(path.extension())==L".tmp"
        ||importPathKey(path.extension())==L".arcproj"||name==L"cmakecache.txt";
}

std::filesystem::path deletionTemporaryPath(
    const std::filesystem::path& path,
    const Core::Uuid id)
{
    std::filesystem::path result = path;
    result += "." + id.toString() + ".delete.tmp";
    return result;
}

bool rollbackRename(
    const std::filesystem::path& source,
    const std::filesystem::path& destination)
{
    std::error_code error;
    std::filesystem::rename(source, destination, error);
    return !error;
}
}

AssetFileOperations::AssetFileOperations(
    std::filesystem::path assetRoot,
    AssetRegistry& registry)
    : assetRoot_(std::filesystem::absolute(std::move(assetRoot)).lexically_normal())
    , registry_(registry)
{
}

AssetSourceImportResult AssetFileOperations::importFiles(
    const std::vector<std::filesystem::path>& sources,
    const std::filesystem::path& destination,
    AssetImportConflictPolicy policy, bool previewOnly)
{
    AssetSourceImportResult result;
    std::vector<std::filesystem::path> copied;
    std::vector<std::string> hashes;
    const auto within=[](const auto& root,const auto& path) {
        const auto relative=path.lexically_relative(root);
        return !relative.empty()&&!relative.is_absolute()&&*relative.begin()!="..";
    };
    try {
        const auto root=std::filesystem::canonical(assetRoot_);
        const auto targetRelative=destination.empty()||destination=="."
            ?std::optional(std::filesystem::path(".")):normalizeRelative(destination);
        if(!targetRelative)throw std::runtime_error("Destination must be relative to Assets");
        const auto target=(root/ *targetRelative).lexically_normal();
        if(!within(root,std::filesystem::weakly_canonical(target)))
            throw std::runtime_error("Destination escapes Assets");
        if(sources.empty())throw std::runtime_error("Select at least one source file or folder");
        std::map<std::wstring,std::filesystem::path> destinationOwners;
        const auto append=[&](const auto& source,const auto& relative,bool directory=false) {
            const auto key=importPathKey(relative);
            const auto owner=destinationOwners.find(key);
            if(owner!=destinationOwners.end()&&owner->second==source)return;
            AssetSourceImportFile file;file.source=source;file.relativePath=relative;file.directory=directory;
            const auto output=(root/relative).lexically_normal();
            if(!visibleImportPath(relative)||!within(root,output)||!within(root,std::filesystem::weakly_canonical(output))) {
                file.error=AssetSourceImportError::InvalidPath;file.message="Destination escapes Assets or is excluded by the asset scanner";
            }else if(std::filesystem::exists(output)||std::filesystem::exists(AssetMetadataSerializer::metaPathFor(output))
                ||registry_.find(relative)) {
                file.error=AssetSourceImportError::DestinationExists;file.message="Destination or identity sidecar already exists";
            }
            // Windows destinations are case insensitive. equivalent() cannot
            // compare two not-yet-created paths, so compare folded UTF-16 names.
            if(owner!=destinationOwners.end()){file.error=AssetSourceImportError::DestinationExists;file.message="Two sources target the same project path";}
            else destinationOwners.emplace(key,source);
            if(!directory)file.bytes=std::filesystem::file_size(source);
            result.files.push_back(std::move(file));
        };
        // Canonicalize first so parent selections subsume children regardless of
        // input order. Do not follow directory links during recursive traversal.
        std::vector<std::filesystem::path> selected;
        for(const auto& requested:sources) {
            std::error_code ec;const auto canonical=std::filesystem::canonical(requested,ec);
            if(ec){AssetSourceImportFile file;file.source=requested;file.error=AssetSourceImportError::InvalidPath;file.message=ec.message();result.files.push_back(std::move(file));continue;}
            if(std::filesystem::is_symlink(requested)){AssetSourceImportFile file;file.source=requested;file.error=AssetSourceImportError::InvalidPath;file.message="Symbolic-link sources are not supported";result.files.push_back(std::move(file));continue;}
            if(std::ranges::none_of(selected,[&](const auto& previous){return importPathKey(previous)==importPathKey(canonical);}))selected.push_back(canonical);
        }
        const auto allSelected=selected;
        std::erase_if(selected,[&](const auto& candidate){
            return std::ranges::any_of(allSelected,[&](const auto& parent){return candidate!=parent&&std::filesystem::is_directory(parent)&&within(parent,candidate);});
        });
        for(const auto& source:selected) {
            const auto& requested=source;
            AssetSourceImportFile failed;failed.source=requested;
            try {
                const auto relative=(*targetRelative/source.filename()).lexically_normal();
                if(std::filesystem::is_directory(source)) {
                    failed.relativePath=relative;failed.directory=true;
                    if(within(source,std::filesystem::weakly_canonical(root/relative)))throw std::runtime_error("Cannot import a folder into itself or its descendants");
                    if(excludedImportEntry(source,true))throw std::runtime_error("Selected folder is excluded from resource import");
                    if(std::filesystem::exists(root/relative)||registry_.find(relative)) {
                        if(policy==AssetImportConflictPolicy::SkipExisting&&std::filesystem::is_directory(root/relative)) {
                            failed.skipped=true;failed.message="Existing folder retained; entire source folder skipped";
                            result.files.push_back(std::move(failed));continue;
                        }
                        failed.error=AssetSourceImportError::DestinationExists;throw std::runtime_error("Destination folder already exists; folders are not merged");
                    }
                    append(source,relative,true);
                    std::set<std::filesystem::path> packageFiles;
                    std::vector<std::filesystem::path> models;
                    for(auto it=std::filesystem::recursive_directory_iterator(source);it!=std::filesystem::recursive_directory_iterator();++it) {
                        const auto input=it->path();const auto child=input.lexically_relative(source);
                        const bool directory=it->is_directory();
                        if(it->is_symlink()||!within(source,std::filesystem::canonical(input)))throw std::runtime_error("Folder contains a symbolic link or an escaping path");
                        if(excludedImportEntry(input,directory)) {
                            AssetSourceImportFile excluded;excluded.source=input;excluded.relativePath=relative/child;
                            excluded.directory=directory;excluded.skipped=true;excluded.message="Excluded metadata, hidden entry or build/cache entry";
                            result.files.push_back(std::move(excluded));if(directory)it.disable_recursion_pending();continue;
                        }
                        if(!directory&&!it->is_regular_file())throw std::runtime_error("Folder contains a non-regular file");
                        append(input,relative/child,directory);
                        if(!directory){packageFiles.insert(child);if(AssetScanner::assetTypeForPath(input)==AssetType::Model)models.push_back(input);}
                    }
                    for(const auto& model:models) {
                        std::string error;const auto inputs=modelSourceFiles(model,error,source);
                        if(!inputs){failed.source=model;failed.error=AssetSourceImportError::InvalidModel;throw std::runtime_error(error);}
                        for(const auto& input:*inputs)if(!packageFiles.contains(input)) {
                            failed.source=model;failed.error=AssetSourceImportError::InvalidModel;throw std::runtime_error("Model references an excluded dependency");
                        }
                    }
                    continue;
                }
                if(!std::filesystem::is_regular_file(source))throw std::runtime_error("Source is not a regular file");
                const auto type=AssetScanner::assetTypeForPath(source);
                if(!type) {
                    failed.error=AssetSourceImportError::UnsupportedType;
                    throw std::runtime_error("Unsupported selected source type; select the model for external buffers");
                }
                if(policy==AssetImportConflictPolicy::SkipExisting&&std::filesystem::is_regular_file(root/relative)) {
                    // Skip the entire model package, not just its container.
                    failed.source=source;failed.relativePath=relative;failed.skipped=true;
                    failed.message="Existing asset retained; source package skipped";
                    result.files.push_back(std::move(failed));continue;
                }
                if(*type==AssetType::Model) {
                    std::string error;const auto inputs=modelSourceFiles(source,error);
                    if(!inputs){failed.error=AssetSourceImportError::InvalidModel;throw std::runtime_error(error);}
                    for(const auto& input:*inputs)append(source.parent_path()/input,(*targetRelative/input).lexically_normal());
                }else append(source,relative);
            }catch(const std::exception& error) {
                if(failed.error==AssetSourceImportError::None)failed.error=AssetSourceImportError::InvalidPath;
                failed.message=error.what();result.files.push_back(std::move(failed));
            }
        }
        for(const auto& file:result.files)if(!file.skipped) {
            if(file.directory)++result.directoryCount;
            else{++result.fileCount;result.totalBytes+=file.bytes;}
        }
        if(std::ranges::any_of(result.files,[](const auto& file){return file.error!=AssetSourceImportError::None;})) {
            for(auto& file:result.files)if(file.error==AssetSourceImportError::None&&!file.skipped) {
                file.error=AssetSourceImportError::BatchAborted;file.message="Batch rejected before copying any files";
            }
            result.message="Resolve the reported conflicts or invalid sources and retry";return result;
        }
        // Freeze every input before any project write; verify copied bytes too.
        for(const auto& file:result.files) {
            std::string error;
            const auto hash=file.skipped||file.directory?std::optional(std::string{}):AssetCache::hashFile(file.source,&error);
            if(!hash)throw std::runtime_error(error);
            hashes.push_back(*hash);
        }
        if(previewOnly){result.succeeded=true;return result;}
        for(std::size_t i=0;i<result.files.size();++i) {
            auto& file=result.files[i];if(file.skipped)continue;
            try {
                const auto output=root/file.relativePath;
                if(!within(root,std::filesystem::weakly_canonical(output)))throw std::runtime_error("Destination changed or escapes Assets");
                if(std::filesystem::exists(AssetMetadataSerializer::metaPathFor(output)))throw std::runtime_error("Destination metadata appeared during import");
                if(file.directory) {
                    std::filesystem::create_directories(output.parent_path());
                    if(!std::filesystem::create_directory(output))throw std::runtime_error("Destination folder appeared during import; folders are not merged");
                    file.copied=true;continue;
                }
                std::filesystem::create_directories(output.parent_path());
                auto staged=output;staged+="."+Core::Uuid::generate().toString()+".import.tmp";
                copied.push_back(staged);
                if(!std::filesystem::copy_file(file.source,staged,std::filesystem::copy_options::none))throw std::runtime_error("Unable to copy source");
                if(AssetCache::hashFile(staged)!=std::optional(hashes[i])||AssetCache::hashFile(file.source)!=std::optional(hashes[i])) {
                    file.error=AssetSourceImportError::SourceChanged;throw std::runtime_error("Source changed while copying; retry import");
                }
                if(std::filesystem::exists(output)||std::filesystem::exists(AssetMetadataSerializer::metaPathFor(output)))
                    throw std::runtime_error("Destination appeared during import");
                std::filesystem::rename(staged,output);
                copied.back()=output;file.copied=true;
            }catch(const std::exception& error) {
                if(file.error==AssetSourceImportError::None)file.error=AssetSourceImportError::IoError;
                file.message=error.what();throw;
            }
        }
        result.succeeded=true;return result;
    }catch(const std::exception& error) {
        result.message=error.what();
        bool restored=true;
        for(auto it=copied.rbegin();it!=copied.rend();++it) {
            std::error_code failure;std::filesystem::remove(*it,failure);restored=!failure&&restored;
        }
        for(auto& file:result.files) {
            if(file.copied){std::error_code ignored;file.copied=std::filesystem::exists(assetRoot_/file.relativePath,ignored)||bool(ignored);}
            if(file.error==AssetSourceImportError::None&&!file.skipped){file.error=AssetSourceImportError::BatchAborted;file.message="Import failed; copied files rolled back where possible";}
        }
        if(!restored)result.message+="; rollback incomplete: inspect entries still marked copied";
        return result;
    }
}

std::optional<AssetRemovalPlan> AssetFileOperations::planRemoval(
    std::vector<std::filesystem::path> paths,std::string& message) const
try {
    message.clear();AssetRemovalPlan plan;
    if(std::filesystem::is_symlink(assetRoot_))throw std::runtime_error("A symbolic-link Assets root cannot be archived");
    plan.root=std::filesystem::canonical(assetRoot_);
    const auto within=[](const auto& root,const auto& path){const auto r=path.lexically_relative(root);return !r.empty()&&!r.is_absolute()&&*r.begin()!="..";};
    const auto project=plan.root.parent_path();
    const auto archiveRoot=std::filesystem::weakly_canonical(project/".arc"/"Trash");
    if(!within(project,archiveRoot))throw std::runtime_error("Project archive escapes the project root");
    plan.archive=archiveRoot/Core::Uuid::generate().toString();
    for(auto& path:paths){auto normalized=normalizeRelative(path);if(!normalized||*normalized==".")throw std::runtime_error("Cannot remove the Assets root or an unsafe path");path=*normalized;}
    std::ranges::sort(paths);paths.erase(std::unique(paths.begin(),paths.end()),paths.end());
    for(const auto& path:paths) {
        const auto absolute=plan.root/path;
        if(!within(plan.root,std::filesystem::canonical(absolute))||std::filesystem::is_symlink(absolute))throw std::runtime_error("Removal path escapes Assets or is a symbolic link");
        bool covered=false;
        for(const auto& selected:plan.requestedPaths)if(std::filesystem::is_directory(plan.root/selected)&&within(selected,path)){covered=true;break;}
        if(!covered)plan.requestedPaths.push_back(path);
    }
    std::vector<std::filesystem::path> entries=plan.requestedPaths;
    for(const auto& path:plan.requestedPaths)if(std::filesystem::is_regular_file(plan.root/path)&&path.extension()!=".meta") {
        const auto meta=AssetMetadataSerializer::metaPathFor(path);
        if(std::filesystem::exists(plan.root/meta)&&std::ranges::find(entries,meta)==entries.end())entries.push_back(meta);
    }
    for(const auto& path:entries) {
        AssetRemovalEntry entry;entry.relativePath=path;entry.directory=std::filesystem::is_directory(plan.root/path);
        const auto observe=[&](const std::filesystem::path& file){
            if(std::filesystem::is_symlink(file)||!within(plan.root,std::filesystem::canonical(file)))throw std::runtime_error("Symbolic links are not supported in asset removal");
            if(std::filesystem::is_regular_file(file)){const auto size=std::filesystem::file_size(file);entry.stamps.push_back({file.lexically_relative(plan.root),{size,std::filesystem::last_write_time(file)}});entry.bytes+=size;++entry.files;}
        };
        observe(plan.root/path);
        if(entry.directory)for(const auto& child:std::filesystem::recursive_directory_iterator(plan.root/path))observe(child.path());
        std::ranges::sort(entry.stamps);plan.bytes+=entry.bytes;plan.files+=entry.files;plan.entries.push_back(std::move(entry));
    }
    std::set<Core::Uuid> removed,dependents;
    const auto records=registry_.records();
    for(const auto& record:records)for(const auto& entry:plan.entries) {
        const auto source=AssetRegistry::pathKey(record.relativePath);
        const auto selected=AssetRegistry::pathKey(entry.relativePath);
        if(source==selected||(entry.directory&&source.starts_with(selected+"/"))){removed.insert(record.id);break;}
    }
    // Most model resources are virtual views. Only independently registered
    // records must be unregistered; removing their owner also removes the views.
    for(const auto& record:records)if(removed.contains(record.id)&&record.type==AssetType::Model)
        for(const auto& [key,value]:record.importSettings)if(key.starts_with("model.id/"))
            if(const auto* text=std::get_if<std::string>(&value))if(auto resource=Core::Uuid::parse(*text))
                if(std::ranges::any_of(records,[&](const auto& candidate){return candidate.id==*resource;}))removed.insert(*resource);
    const auto gather=[&](Core::Uuid id){for(const auto* dependent:registry_.findDependents(id))if(!removed.contains(dependent->id))dependents.insert(dependent->id);};
    for(const auto id:removed){gather(id);const auto* record=registry_.find(id);if(record->type==AssetType::Model)for(const auto& [key,value]:record->importSettings)
        if(key.starts_with("model.id/"))if(const auto* text=std::get_if<std::string>(&value))if(auto resource=Core::Uuid::parse(*text))gather(*resource);}
    plan.assets.assign(removed.begin(),removed.end());plan.dependents.assign(dependents.begin(),dependents.end());
    if(plan.entries.empty())throw std::runtime_error("Select at least one asset or folder");
    return plan;
}catch(const std::exception& error){message=error.what();return {};}

AssetFileOperationResult AssetFileOperations::archiveRemoval(const AssetRemovalPlan& plan,bool allowReferenced)
{
    std::string message;auto current=planRemoval(plan.requestedPaths,message);
    if(!current)return failure(AssetFileOperationError::InvalidPath,message);
    if(!allowReferenced&&!current->dependents.empty())return failure(AssetFileOperationError::Referenced,"Assets are referenced by other resources",current->dependents);
    if(current->root!=plan.root||current->assets!=plan.assets||current->dependents!=plan.dependents||current->entries.size()!=plan.entries.size())return failure(AssetFileOperationError::RegistryConflict,"Assets changed; review a new removal plan");
    for(std::size_t i=0;i<plan.entries.size();++i)if(current->entries[i].relativePath!=plan.entries[i].relativePath||current->entries[i].stamps!=plan.entries[i].stamps)return failure(AssetFileOperationError::RegistryConflict,"Files changed; review a new removal plan");
    // Archive destination comes from this execution's freshly validated plan.
    std::error_code archiveError;const bool archiveExists=std::filesystem::exists(plan.archive,archiveError);
    if(plan.archive.parent_path()!=current->archive.parent_path()||!Core::Uuid::parse(plan.archive.filename().string())||archiveExists||archiveError)return failure(AssetFileOperationError::InvalidPath,"Archive destination changed or already exists");
    const auto archive=plan.archive;
    const auto previous=registry_.records();std::vector<std::pair<std::filesystem::path,std::filesystem::path>> staged;
    try {
        for(const auto& entry:current->entries) {
            const auto from=current->root/entry.relativePath,to=archive/entry.relativePath;
            std::filesystem::create_directories(to.parent_path());
            std::filesystem::rename(from,to);staged.emplace_back(from,to);
        }
        for(auto id:current->assets)if(!registry_.unregisterAsset(id))throw std::runtime_error("Unable to unregister selected assets");
    }catch(const std::exception& error){
        bool restored=registry_.replaceRecords(previous);
        for(auto it=staged.rbegin();it!=staged.rend();++it)restored=rollbackRename(it->second,it->first)&&restored;
        return failure(AssetFileOperationError::IoError,std::string(error.what())+(restored?"; source files restored":"; rollback incomplete, inspect "+archive.string()));
    }
    const auto archiveUtf8=archive.u8string();
    return {AssetFileOperationError::None,"Moved to project archive: "+std::string(archiveUtf8.begin(),archiveUtf8.end()),current->dependents};
}

AssetFileOperationResult AssetFileOperations::move(
    const Core::Uuid id,
    const std::filesystem::path& newRelativePath)
{
    const AssetRecord* found = registry_.find(id);
    if (found == nullptr)
        return failure(AssetFileOperationError::AssetNotFound, "Asset is not registered");
    const AssetRecord original = *found;
    const auto normalized = normalizeRelative(newRelativePath);
    if (!normalized.has_value())
        return failure(AssetFileOperationError::InvalidPath, "Destination asset path is unsafe");
    if (*normalized == original.relativePath)
        return {};

    const auto targetType = AssetScanner::assetTypeForPath(*normalized);
    if (!targetType.has_value() || *targetType != original.type)
    {
        return failure(
            AssetFileOperationError::TypeMismatch,
            "Destination extension does not match the asset type");
    }
    if (const AssetRecord* owner = registry_.find(*normalized);
        owner != nullptr && owner->id != id)
    {
        return failure(
            AssetFileOperationError::DestinationExists,
            "Destination path is already registered to another asset");
    }

    const std::filesystem::path sourcePath = assetRoot_ / original.relativePath;
    const std::filesystem::path sourceMetadata =
        AssetMetadataSerializer::metaPathFor(sourcePath);
    const std::filesystem::path destinationPath = assetRoot_ / *normalized;
    const std::filesystem::path destinationMetadata =
        AssetMetadataSerializer::metaPathFor(destinationPath);
    std::error_code error;
    if (!std::filesystem::is_regular_file(sourcePath, error))
        return failure(AssetFileOperationError::SourceMissing, "Source asset file is missing");
    error.clear();
    if (!std::filesystem::is_regular_file(sourceMetadata, error))
        return failure(AssetFileOperationError::MetadataMissing, "Source asset metadata is missing");
    error.clear();
    if (std::filesystem::exists(destinationPath, error)
        || std::filesystem::exists(destinationMetadata, error))
    {
        return failure(AssetFileOperationError::DestinationExists, "Destination file already exists");
    }
    if (error)
        return failure(AssetFileOperationError::IoError, "Unable to inspect the destination path");

    std::vector<std::tuple<std::filesystem::path,std::string,std::string>> dependentModels;
    for(const auto* dependent:registry_.findDependents(id))if(dependent->type==AssetType::Model&&dependent->id!=id) {
        const auto path=assetRoot_/dependent->relativePath;std::string message;
        auto rewritten=relocatedModelSource(path,path,assetRoot_,message,sourcePath,destinationPath);
        if(!rewritten)return failure(AssetFileOperationError::IoError,message);
        std::ifstream input(path,std::ios::binary);std::string before(std::istreambuf_iterator<char>(input),{});
        dependentModels.emplace_back(path,std::move(before),std::move(*rewritten));
    }
    auto restoreDependents=[&](){bool restored=true;for(const auto& [path,before,after]:dependentModels)restored=Core::writeTextFileAtomic(path,before)&&restored;return restored;};
    std::optional<std::string> relocated;
    std::string originalModel;
    if(original.type==AssetType::Model&&sourcePath.parent_path()!=destinationPath.parent_path()) {
        std::string message;relocated=relocatedModelSource(sourcePath,destinationPath,assetRoot_,message);
        if(!relocated)return failure(AssetFileOperationError::IoError,message);
        std::ifstream input(sourcePath,std::ios::binary);originalModel.assign(std::istreambuf_iterator<char>(input),{});
    }
    std::filesystem::create_directories(destinationPath.parent_path(), error);
    if (error)
        return failure(AssetFileOperationError::IoError, "Unable to create the destination directory");

    std::filesystem::rename(sourcePath, destinationPath, error);
    if (error)
        return failure(AssetFileOperationError::IoError, "Unable to move the source asset");
    std::filesystem::rename(sourceMetadata, destinationMetadata, error);
    if (error)
    {
        const bool rolledBack = rollbackRename(destinationPath, sourcePath);
        return failure(
            AssetFileOperationError::IoError,
            rolledBack
                ? "Unable to move asset metadata; source move was rolled back"
                : "Unable to move asset metadata and source rollback failed");
    }

    if(relocated&&!Core::writeTextFileAtomic(destinationPath,*relocated)) {
        const bool metadataBack=rollbackRename(destinationMetadata,sourceMetadata);
        const bool sourceBack=rollbackRename(destinationPath,sourcePath);
        return failure(AssetFileOperationError::IoError,metadataBack&&sourceBack?"Model URI rewrite failed; move rolled back":"Model URI rewrite and rollback failed");
    }
    for(const auto& [path,before,after]:dependentModels)if(!Core::writeTextFileAtomic(path,after)) {
        const bool restored=restoreDependents();
        if(relocated)static_cast<void>(Core::writeTextFileAtomic(destinationPath,originalModel));
        const bool metaBack=rollbackRename(destinationMetadata,sourceMetadata),fileBack=rollbackRename(destinationPath,sourcePath);
        return failure(AssetFileOperationError::IoError,restored&&metaBack&&fileBack?"Dependent model rewrite failed; move rolled back":"Dependent model rewrite and rollback failed");
    }
    if (!registry_.updatePath(id, *normalized))
    {
        const bool contentRolledBack=restoreDependents()&&(!relocated||Core::writeTextFileAtomic(destinationPath,originalModel));
        const bool metadataRolledBack = rollbackRename(destinationMetadata, sourceMetadata);
        const bool sourceRolledBack = rollbackRename(destinationPath, sourcePath);
        return failure(
            AssetFileOperationError::RegistryConflict,
            contentRolledBack && metadataRolledBack && sourceRolledBack
                ? "Unable to update the asset registry; file moves were rolled back"
                : "Unable to update the asset registry and file rollback failed");
    }
    return {};
}

AssetFileOperationResult AssetFileOperations::remove(
    const Core::Uuid id,
    const bool allowReferenced)
{
    const AssetRecord* found = registry_.find(id);
    if (found == nullptr)
        return failure(AssetFileOperationError::AssetNotFound, "Asset is not registered");
    const AssetRecord original = *found;

    const auto dependentRecords = registry_.findDependents(id);
    std::vector<Core::Uuid> dependents;
    dependents.reserve(dependentRecords.size());
    for (const AssetRecord* dependent : dependentRecords)
        dependents.push_back(dependent->id);
    if (!allowReferenced && !dependents.empty())
    {
        return failure(
            AssetFileOperationError::Referenced,
            "Asset is referenced by other resources",
            std::move(dependents));
    }

    const std::filesystem::path sourcePath = assetRoot_ / original.relativePath;
    const std::filesystem::path metadataPath =
        AssetMetadataSerializer::metaPathFor(sourcePath);
    std::error_code error;
    const bool sourceExists = std::filesystem::exists(sourcePath, error);
    if (error)
        return failure(AssetFileOperationError::IoError, "Unable to inspect the source asset");
    const bool metadataExists = std::filesystem::exists(metadataPath, error);
    if (error)
        return failure(AssetFileOperationError::IoError, "Unable to inspect the asset metadata");
    if (sourceExists && !metadataExists)
        return failure(AssetFileOperationError::MetadataMissing, "Asset metadata is missing");

    const std::filesystem::path sourceTemporary = deletionTemporaryPath(sourcePath, id);
    const std::filesystem::path metadataTemporary = deletionTemporaryPath(metadataPath, id);
    if (std::filesystem::exists(sourceTemporary, error)
        || std::filesystem::exists(metadataTemporary, error))
    {
        return failure(AssetFileOperationError::DestinationExists, "A pending deletion file already exists");
    }
    if (error)
        return failure(AssetFileOperationError::IoError, "Unable to inspect deletion paths");

    if (sourceExists)
    {
        std::filesystem::rename(sourcePath, sourceTemporary, error);
        if (error)
            return failure(AssetFileOperationError::IoError, "Unable to stage the source asset for deletion");
    }
    if (metadataExists)
    {
        std::filesystem::rename(metadataPath, metadataTemporary, error);
        if (error)
        {
            const bool rolledBack = !sourceExists
                || rollbackRename(sourceTemporary, sourcePath);
            return failure(
                AssetFileOperationError::IoError,
                rolledBack
                    ? "Unable to stage metadata for deletion; source was restored"
                    : "Unable to stage metadata for deletion and source restore failed");
        }
    }

    if (!registry_.unregisterAsset(id))
    {
        const bool metadataRolledBack = !metadataExists
            || rollbackRename(metadataTemporary, metadataPath);
        const bool sourceRolledBack = !sourceExists
            || rollbackRename(sourceTemporary, sourcePath);
        return failure(
            AssetFileOperationError::RegistryConflict,
            metadataRolledBack && sourceRolledBack
                ? "Unable to remove the registry record; files were restored"
                : "Unable to remove the registry record and file restore failed");
    }

    if (sourceExists)
        std::filesystem::remove(sourceTemporary, error);
    error.clear();
    if (metadataExists)
        std::filesystem::remove(metadataTemporary, error);
    return {AssetFileOperationError::None, {}, std::move(dependents)};
}
}
