#pragma once
#include <Arc/Core/Diagnostics.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Editor/AssistantMemory.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Project/ProjectContext.h>
namespace Arc::Editor {
class EditorDiagnostics final {
    Core::DiagnosticHub* hub_;
    std::optional<Core::DiagnosticScope> scope_;
public:
    explicit EditorDiagnostics(Core::DiagnosticHub& hub=Core::diagnostics()):hub_(&hub){}
    ~EditorDiagnostics(){try{close();}catch(...){}}
    void refresh(const Project::ProjectContext& project,const EditorServices& services,const Assets::AssetRegistry& assets,
        const Assistant::FailureDetail* currentAssistantFailure=nullptr);
    void close();
    [[nodiscard]] bool canNavigate(const Core::Diagnostic& diagnostic,const Project::ProjectContext& project,
        const EditorServices& services,const Assets::AssetRegistry& assets,
        const std::function<bool(const Core::DiagnosticLocation&)>& sourceTargetExists={})const;
};
}
