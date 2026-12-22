#pragma once
#include <Arc/Assets/Flipbook.h>
#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Core/AtomicFile.h>
#include <Arc/Editor/EditorCommand.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Project/ProjectContext.h>
#include <fstream>
namespace Arc::Editor {
inline std::optional<Animation::Sample> previewFlipbook(std::shared_ptr<const Animation::Flipbook> asset,std::size_t state,double time) {
    Animation::FlipbookPlayer preview;if(!preview.bind(std::move(asset),state)||!preview.seek(time))return {};return preview.sample();
}
// Asset-file history with optimistic source-content checks. No directory cleanup,
// resource UUID changes or scene pose writes; watcher/import queue refresh follows.
class EditFlipbookCommand final : public IEditorCommand {
public:
    EditFlipbookCommand(const Project::ProjectContext& project,Assets::AssetRegistry& assets,Core::Uuid id,Core::Uuid document,std::size_t documentGeneration,
        std::string expectedHash,Animation::Flipbook value,std::shared_ptr<std::string> error={})
        :project_(project),assets_(assets),id_(id),document_(document),documentGeneration_(documentGeneration),expected_(std::move(expectedHash)),value_(std::move(value)),error_(std::move(error)){}
    std::string_view label()const noexcept override{return "Edit Flipbook";}
    bool execute(EditorServices& services)override {
        std::string error;if(!Animation::valid(value_,error))return fail(error);
        for(const auto& c:value_.clips)for(const auto& f:c.frames)if(!assets_.isValidReference(f.texture,Assets::AssetType::Texture))return fail("Invalid frame texture reference");
        if(!prepared_) {
            if(!context(services))return false;
            std::error_code ec;if(std::filesystem::file_size(path_,ec)>4*1024*1024||ec)return fail("Flipbook source unavailable or exceeds 4 MiB");
            std::ifstream in(path_,std::ios::binary);before_.assign(std::istreambuf_iterator<char>{in},{});if(!in)return fail("Cannot read flipbook source");
            if(Assets::AssetCache::hashText(before_)!=expected_)return fail("Flipbook source changed while reading");
            try{after_=Assets::serializeFlipbook(value_);}catch(const std::exception& e){return fail(e.what());}
            prepared_=true;
        }
        return replace(services,after_);
    }
    bool undo(EditorServices& services)override{return prepared_&&replace(services,before_);}
private:
    bool fail(const std::string& text){if(error_)*error_=text;return false;}
    bool context(EditorServices& services) {
        if(!services.isEditing()||!services.projectContext()||services.projectContext()->sessionId()!=project_.sessionId()
            ||!document_.isValid()||services.documentId()!=document_||services.documentGeneration()!=documentGeneration_)return fail("Flipbook edit context is stale");
        const auto* record=assets_.find(id_);if(!record||record->type!=Assets::AssetType::Flipbook)return fail("Flipbook resource is missing");
        std::error_code ec;const auto root=std::filesystem::weakly_canonical(project_.assetsPath(),ec);
        const auto path=std::filesystem::weakly_canonical(project_.assetsPath()/record->relativePath,ec);const auto relative=path.lexically_relative(root);
        if(ec||relative.empty()||relative.is_absolute())return fail("Invalid flipbook path");for(const auto& part:relative)if(part=="..")return fail("Flipbook path escapes this project");
        const auto meta=Assets::AssetMetadataSerializer::load(Assets::AssetMetadataSerializer::metaPathFor(path));
        if(!meta||meta.metadata->id!=id_||meta.metadata->type!=Assets::AssetType::Flipbook)return fail("Flipbook identity changed");
        path_=path;return true;
    }
    bool replace(EditorServices& services,const std::string& text) {
        if(!context(services))return false;
        std::string error;const auto hash=Assets::AssetCache::hashFile(path_,&error);if(!hash||*hash!=expected_)return fail("Flipbook source changed outside this command");
        if(!Core::writeTextFileAtomic(path_,text,&error))return fail(error);
        expected_=Assets::AssetCache::hashText(text);
        static_cast<void>(assets_.setImportStatus(id_,Assets::AssetImportStatus::NotImported));if(error_)error_->clear();return true;
    }
    const Project::ProjectContext& project_;Assets::AssetRegistry& assets_;Core::Uuid id_,document_;
    std::size_t documentGeneration_=0;
    std::string expected_,before_,after_;Animation::Flipbook value_;std::filesystem::path path_;
    std::shared_ptr<std::string> error_;bool prepared_=false;
};
}
