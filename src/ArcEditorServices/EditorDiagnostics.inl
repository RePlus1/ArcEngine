#include <Arc/Editor/EditorDiagnostics.h>
#include <Arc/Scripting/Diagnostics.h>
#include <map>
namespace Arc::Editor {
namespace {
Core::DiagnosticScope editorDiagnosticScope(const Project::ProjectContext& project,const EditorServices& services) {
    return {project.definition().projectId,project.sessionId(),services.documentId(),services.documentGeneration(),
        services.editEpoch(),services.runtimeSceneGeneration(),services.isRunning()};
}
}
void EditorDiagnostics::close() {
    if(scope_)for(auto system:{Core::DiagnosticSystem::Scripting,Core::DiagnosticSystem::Physics,Core::DiagnosticSystem::Assets,Core::DiagnosticSystem::Assistant,Core::DiagnosticSystem::Project,Core::DiagnosticSystem::Recovery,Core::DiagnosticSystem::Graph})hub_->resolve(*scope_,system);
    scope_.reset();
}
void EditorDiagnostics::refresh(const Project::ProjectContext& project,const EditorServices& services,const Assets::AssetRegistry& assets,
    const Assistant::FailureDetail* assistant) {
    const auto scope=editorDiagnosticScope(project,services);if(scope_ && *scope_!=scope)close();scope_=scope;
    std::vector<Core::Diagnostic> scripts,physics,resources,ai;
    for(const auto& source:services.scriptDiagnostics()) {
        if(source.project.isValid() && (source.project!=scope.project||source.projectSession!=scope.session))continue;
        if(source.resolved || source.severity==Scripting::ScriptDiagnosticSeverity::Info)continue;
        auto d=Scripting::diagnosticRecord(source,scope);
        (d.system==Core::DiagnosticSystem::Physics?physics:scripts).push_back(std::move(d));
    }
    for(auto status:{Assets::AssetImportStatus::Failed,Assets::AssetImportStatus::Missing})for(const auto* asset:assets.findByStatus(status)) {
        Core::Diagnostic d;d.scope=scope;d.system=Core::DiagnosticSystem::Assets;d.location.asset=asset->id;d.location.source=asset->relativePath.generic_string();
        d.code=status==Assets::AssetImportStatus::Missing?Core::DiagnosticCode::ResourceMissing:Core::DiagnosticCode::InvalidData;
        d.message=asset->errorMessage;d.disposition=Core::DiagnosticDisposition::PreviousRetained;
        d.recommendation="Restore or repair this asset, then reimport";resources.push_back(std::move(d));
    }
    std::map<Core::Uuid,std::string> missingDependencies;
    for(const auto& issue:assets.validateDependencies())if(issue.code==Assets::AssetDependencyIssueCode::Missing) {
        const auto* asset=assets.find(issue.asset);
        if(!asset||asset->status==Assets::AssetImportStatus::Missing||asset->status==Assets::AssetImportStatus::Failed)continue;
        // The active document is diagnosed from live entities, not its last saved dependency list.
        if(services.scenePath()&&Assets::AssetRegistry::pathKey((project.assetsPath()/asset->relativePath).lexically_normal())
            ==Assets::AssetRegistry::pathKey(services.scenePath()->lexically_normal()))continue;
        auto& message=missingDependencies[issue.asset];if(!message.empty())message+='\n';message+=issue.message;
    }
    for(const auto& [id,message]:missingDependencies) {
        Core::Diagnostic d;d.scope=scope;d.system=Core::DiagnosticSystem::Assets;
        d.code=Core::DiagnosticCode::ResourceMissing;d.stage=Core::DiagnosticStage::Validate;
        d.location.asset=id;d.location.source=assets.find(id)->relativePath.generic_string();d.message=message;
        d.disposition=Core::DiagnosticDisposition::PreviousRetained;
        d.recommendation="Open this document and replace its missing references, or restore the original resources";
        resources.push_back(std::move(d));
    }
    const auto* scene=services.isRunning()?services.runtimeScene():&services.editScene();
    if(scene)for(const auto entity:scene->borrowEntities()) {
        const auto reference=[&](Core::Uuid id,Assets::AssetType expected,Core::Uuid instance=Core::Uuid{}) {
            if(!id.isValid())return; // An empty optional slot is not a missing resource.
            const auto* asset=assets.find(id);
            if(asset&&asset->status!=Assets::AssetImportStatus::Missing
                &&assets.isValidReference(id,expected))return;
            if(std::any_of(resources.begin(),resources.end(),[&](const auto& d){
                return d.location.entity==entity.id&&d.location.asset==id&&d.location.scriptInstance==instance;
            }))return;
            Core::Diagnostic d;d.scope=scope;d.system=Core::DiagnosticSystem::Assets;
            d.code=Core::DiagnosticCode::ResourceMissing;d.stage=Core::DiagnosticStage::Validate;
            d.location.entity=entity.id;d.location.asset=id;d.location.scriptInstance=instance;
            d.message="Scene entity references a missing or incompatible resource: "+id.toString();
            d.recommendation="Restore the resource, replace or clear the reference, or remove the entity";
            d.disposition=Core::DiagnosticDisposition::PreviousRetained;resources.push_back(std::move(d));
        };
        if(scene->hasComponent<Scene::SpriteComponent>(entity))reference(scene->getComponent<Scene::SpriteComponent>(entity).textureAsset,Assets::AssetType::Texture);
        if (scene->hasComponent<Scene::AnimatorComponent>(entity)) {
            const auto id = scene->getComponent<Scene::AnimatorComponent>(entity).animationAsset;
            const auto type = assets.isValidReference(id, Assets::AssetType::AnimationGraph)
                ? Assets::AssetType::AnimationGraph : Assets::AssetType::Flipbook;
            reference(id, type);
        }
        if (scene->hasComponent<Scene::SkeletonComponent>(entity)) {
            const auto& skeleton = scene->getComponent<Scene::SkeletonComponent>(entity);
            reference(skeleton.modelAsset, Assets::AssetType::Model);
            for (const auto id : skeleton.skeletonAssets) reference(id, Assets::AssetType::Skeleton);
        }
        if(scene->hasComponent<Scene::MeshRendererComponent>(entity)) {
            const auto& mesh=scene->getComponent<Scene::MeshRendererComponent>(entity);
            reference(mesh.meshAsset,Assets::AssetType::Mesh);
            for(auto id:mesh.materials)reference(id,Assets::AssetType::Material);
        }
        if(scene->hasComponent<Scene::Collider3DComponent>(entity)) {
            const auto& collider=scene->getComponent<Scene::Collider3DComponent>(entity);
            if(collider.shape==4)reference(collider.meshAsset,Assets::AssetType::CollisionMesh);
        }
        if(scene->hasComponent<Scene::ScriptComponent>(entity))for(const auto* script:scene->getComponent<Scene::ScriptComponent>(entity).instances()) {
            reference(script->scriptAsset,Assets::AssetType::Script,script->instanceId);
            for(const auto& [name,value]:script->parameters)if(const auto* id=std::get_if<Core::Uuid>(&value))reference(*id,Assets::AssetType::Unknown,script->instanceId);
            if(script->fields)for(const auto& [name,id]:script->fields->assetReferences)reference(id,Assets::AssetType::Unknown,script->instanceId);
        }
    }
    if(const auto dropped=services.scriptDiagnosticsDropped()) {
        Core::Diagnostic d;d.scope=scope;d.system=Core::DiagnosticSystem::Scripting;d.code=Core::DiagnosticCode::LogOverflow;
        d.severity=Core::DiagnosticSeverity::Warning;d.repeats=dropped;d.message="Script diagnostic retention overflow; oldest ordinary entries were discarded";
        d.disposition=Core::DiagnosticDisposition::PreviousRetained;scripts.push_back(std::move(d));
    }
    if(assistant) {
        Core::Diagnostic d;d.scope=scope;d.system=Core::DiagnosticSystem::Assistant;d.code=Core::DiagnosticCode::AssistantRejected;
        d.detailCode=assistant->code;d.message=assistant->message;
        d.stage=assistant->phase=="transport"?Core::DiagnosticStage::Transport:assistant->phase=="reply"?Core::DiagnosticStage::Reply:
            assistant->phase=="plan"?Core::DiagnosticStage::Prepare:assistant->phase=="apply"?Core::DiagnosticStage::Apply:Core::DiagnosticStage::None;
        if(assistant->command)d.command=static_cast<std::uint32_t>(*assistant->command+1);
        d.disposition=Core::DiagnosticDisposition::Rejected;d.recommendation="Review the host diagnostic and prepare a new request";ai.push_back(std::move(d));
    }
    hub_->reconcile(scope,Core::DiagnosticSystem::Scripting,std::move(scripts));hub_->reconcile(scope,Core::DiagnosticSystem::Physics,std::move(physics));
    hub_->reconcile(scope,Core::DiagnosticSystem::Assets,std::move(resources));hub_->reconcile(scope,Core::DiagnosticSystem::Assistant,std::move(ai));
}
bool EditorDiagnostics::canNavigate(const Core::Diagnostic& d,const Project::ProjectContext& project,const EditorServices& services,const Assets::AssetRegistry& assets,
    const std::function<bool(const Core::DiagnosticLocation&)>& sourceTargetExists)const {
    return hub_->canNavigate(d,editorDiagnosticScope(project,services),[&](const auto& where){
        const auto* scene=services.isRunning()?services.runtimeScene():&services.editScene();if(!scene)return false;
        if(where.entity.isValid() && !scene->isAlive({where.entity}))return false;
        // A missing asset must not prevent navigating to its surviving owner.
        if(!where.entity.isValid() && where.asset.isValid() && !assets.find(where.asset))return false;
        if(where.scriptInstance.isValid()) {
            if(!where.entity.isValid() || !scene->hasComponent<Scene::ScriptComponent>({where.entity}))return false;
            const auto& scripts=scene->getComponent<Scene::ScriptComponent>({where.entity});
            const auto instances=scripts.instances();
            if(std::none_of(instances.begin(),instances.end(),[&](auto* instance){return instance->instanceId==where.scriptInstance;}))return false;
        }
        // Graph/source resolution must be performed by the corresponding typed document owner.
        if(!where.graphNode.empty() || (where.line && !where.source.empty()))return where.asset.isValid() && sourceTargetExists && sourceTargetExists(where);
        return where.entity.isValid()||where.asset.isValid();
    });
}
}
