// Included inside Arc::Editor::Assistant; uses only validated shared references.
namespace {
glm::vec3 planVector(const Json& value, const char* field = "vector")
{
    requirePlan(value.is_array() && value.size() == 3, PlanError::Schema, std::string(field) + ": expected [x,y,z]");
    try { return {number(value[0]), number(value[1]), number(value[2])}; }
    catch (const InvalidPlan& failure) { throw InvalidPlan{failure.code, std::string(field)+": components must be finite numbers representable as floats"}; }
}
std::string entityPreview(const Scene::Scene& scene, Scene::Entity entity)
{
    if (!scene.isAlive(entity)) return "null";
    Json result{{"name", scene.entityName(entity)}, {"components", Json::object()}};
    const auto parent = scene.getComponent<Scene::TransformComponent>(entity).parent;
    result["parent"] = parent ? Json(parent->toString()) : Json(nullptr);
    for (const auto& component : ReflectionRegistry::components())
        if (component.contains(scene, entity))
            result["components"][component.id] = Json::parse(componentJson(component, scene, entity));
    result["extensions"] = Json::parse(Scene::serializeExtensions(scene, entity));
    return result.dump();
}
bool advancedEdit(const Json& item, const std::string& id, const ContextSnapshot& snapshot,
    const Project::ProjectContext& project, const EditorServices& services, const Assets::AssetRegistry& assets,
    Scene::Scene& scene, std::map<std::string, Scene::Entity>& locals,
    std::map<std::string, std::vector<Scene::Entity>>& groups, std::vector<PreviewChange>& changes,
    ExecutionReceipt& receipt, AssetGuards& guards, FileGuards& files, std::size_t& affectedCount)
{
    const bool typed=(id=="component.add"||id=="component.remove"||id=="entity.set_property")&&item.contains("component")&&item.at("component").is_string()&&item.at("component").get<std::string>().starts_with("project.");
    if(typed&&!item.contains("entities")&&item.contains("entity")){auto normalized=item;normalized["entities"]=Json::array({item.at("entity")});normalized.erase("entity");return advancedEdit(normalized,id,snapshot,project,services,assets,scene,locals,groups,changes,receipt,guards,files,affectedCount);}
    const bool custom = typed || id.starts_with("script.instance.");
    const bool high = custom || id == "entity.duplicate" || id == "entity.transform" || id == "entity.arrange"
        || id == "entity.reparent" || id == "entity.delete" || id == "asset.instantiate";
    const bool batch = item.contains("entities") && (id == "entity.set_property" || id == "component.add" || id == "component.remove");
    if (!high && !batch) return false;
    const auto resolve = [&](const Json& reference) {
        requirePlan(reference.is_string(), PlanError::Schema, "Entity references must be UUID or localId strings");
        const auto name = reference.get<std::string>();
        if (const auto found = groups.find(name); found != groups.end()) {
            for (auto entity : found->second) requirePlan(scene.isAlive(entity), PlanError::InvalidReference);
            return found->second;
        }
        if (const auto found = locals.find(name); found != locals.end()) {
            requirePlan(scene.isAlive(found->second), PlanError::InvalidReference);
            return std::vector<Scene::Entity>{found->second};
        }
        const auto uuid = Core::Uuid::parse(name);
        requirePlan(uuid && uuid->isValid(), PlanError::InvalidReference);
        requirePlan(std::any_of(snapshot.entities.begin(), snapshot.entities.end(), [&](const auto& entity) { return entity.id == *uuid; }), PlanError::Forbidden,
            "Target entity is not in the original shared entities; enable Selected entities in Assistant settings > Shared context");
        requirePlan(scene.isAlive({*uuid}), PlanError::InvalidReference);
        return std::vector<Scene::Entity>{{*uuid}};
    };
    std::vector<Scene::Entity> targets;
    if (id != "asset.instantiate") {
        requirePlan(item.contains("entities") && item.at("entities").is_array()
            && !item.at("entities").empty() && item.at("entities").size() <= 64, PlanError::Schema,
            "entities: expected a nonempty array of references, e.g. entities:[\"UUID\"] (at most 64 entries)");
        for (const auto& reference : item.at("entities"))
            for (auto entity : resolve(reference))
                if (std::find(targets.begin(), targets.end(), entity) == targets.end()) targets.push_back(entity);
        requirePlan(targets.size() <= maxBatchEntities, PlanError::ResourceLimit);
    }
    const auto before = scene;
    std::vector<Scene::Entity> created;
    std::string error;
    if (custom) {
        std::vector<std::string> schemaDiagnostics;
        const auto catalog=Scripting::loadScriptComponentCatalog(project.assetsPath(),assets,schemaDiagnostics);
        if(typed) {
            const auto type=text(item,"component",128);const auto* schema=catalog.find(type);
            requirePlan(schema!=nullptr,PlanError::InvalidReference);
            requirePlan(std::any_of(snapshot.assets.begin(),snapshot.assets.end(),[&](auto& a){return a.id==schema->asset;}),PlanError::Forbidden);
            const auto* asset=assets.find(schema->asset);requirePlan(asset!=nullptr,PlanError::InvalidReference);
            const auto root=std::filesystem::canonical(project.assetsPath());guardFile(files,root,project.assetsPath()/asset->relativePath);guards.emplace(asset->id,assetSignature(*asset));
            Core::Uuid instance;if(item.contains("instance")){const auto instanceId=Core::Uuid::parse(text(item,"instance",36));requirePlan(instanceId.has_value(),PlanError::InvalidReference);instance=*instanceId;}
            for(auto entity:targets) {
                if(id=="component.add")requirePlan(catalog.attach(scene,entity,type,error),PlanError::InvalidValue,error);
                else if(id=="component.remove")requirePlan(catalog.remove(scene,entity,type,error,instance),PlanError::InvalidValue,error);
                else {
                    const auto field=text(item,"property",128);const auto f=std::find_if(schema->fields.begin(),schema->fields.end(),[&](auto& f){return f.id==field;});requirePlan(f!=schema->fields.end(),PlanError::InvalidValue);
                    if(f->type=="asset"&&item.at("value").is_string()&&item.at("value")!="") {const auto assetId=Core::Uuid::parse(item.at("value").get<std::string>());requirePlan(assetId&&std::any_of(snapshot.assets.begin(),snapshot.assets.end(),[&](auto& a){return a.id==*assetId;}),PlanError::Forbidden);}
                    requirePlan(catalog.set(scene,entity,type,field,item.at("value").dump(),error,instance),PlanError::InvalidValue,error);
                }
            }
        } else {
            const bool add=id=="script.instance.add";
            for(auto entity:targets) {
                if(add) {
                    const auto assetId=Core::Uuid::parse(text(item,"asset",36));
                    requirePlan(assetId&&std::any_of(snapshot.assets.begin(),snapshot.assets.end(),[&](auto& a){return a.id==*assetId;}),PlanError::Forbidden,
                        "script.instance.add requires an already imported, explicitly shared Lua asset; a new script.propose file has no usable asset UUID yet");
                    const auto* asset=assets.find(*assetId);requirePlan(asset&&asset->type==Assets::AssetType::Script&&asset->status==Assets::AssetImportStatus::Ready,PlanError::InvalidReference);
                    guards.emplace(*assetId,assetSignature(*asset));
                    const Scene::DataComponentSchema* definition=nullptr;for(const auto& [type,schema]:catalog.schemas())if(schema.asset==*assetId)definition=&schema;
                    if(definition){requirePlan(catalog.attach(scene,entity,definition->id,error),PlanError::InvalidValue,error);continue;}
                    if(!scene.hasComponent<Scene::ScriptComponent>(entity))scene.addComponent<Scene::ScriptComponent>(entity).scriptAsset=*assetId;
                    else {auto& scripts=scene.getComponent<Scene::ScriptComponent>(entity);requirePlan(scripts.additional.size()<63,PlanError::ResourceLimit);Scene::ScriptInstance value;value.scriptAsset=*assetId;scripts.additional.push_back(value);}
                } else {
                    requirePlan(scene.hasComponent<Scene::ScriptComponent>(entity),PlanError::InvalidReference);
                    const auto instance=Core::Uuid::parse(text(item,"instance",36));auto& scripts=scene.getComponent<Scene::ScriptComponent>(entity);
                    auto* selected=instance?scripts.find(*instance):nullptr;requirePlan(selected!=nullptr,PlanError::InvalidReference);
                    if(id=="script.instance.enable") {requirePlan(item.at("enabled").is_boolean(),PlanError::Schema);selected->enabled=item.at("enabled");}
                    else if(id=="script.instance.move") {
                        requirePlan(item.at("index").is_number_unsigned(),PlanError::Schema);const auto index=item.at("index").get<std::size_t>();auto list=scripts.instances();requirePlan(index<list.size(),PlanError::InvalidValue);
                        const auto found=std::size_t(std::find(list.begin(),list.end(),selected)-list.begin());
                        if(found<index)for(auto i=found;i<index;++i)std::swap(*list[i],*list[i+1]);
                        else for(auto i=found;i>index;--i)std::swap(*list[i],*list[i-1]);
                    } else {
                        if(scripts.instanceId==*instance) {if(scripts.additional.empty())scene.removeComponent<Scene::ScriptComponent>(entity);else {static_cast<Scene::ScriptInstance&>(scripts)=scripts.additional.front();scripts.additional.erase(scripts.additional.begin());}}
                        else std::erase_if(scripts.additional,[&](auto& s){return s.instanceId==*instance;});
                    }
                }
            }
        }
    } else     if (id == "entity.duplicate") {
        requirePlan(snapshot.includeSubtrees && !services.isPrefabDocument(), PlanError::Forbidden);
        requirePlan(item.at("count").is_number_integer(), PlanError::Schema, "count: expected an integer");
        requirePlan(item.at("count").get<double>() >= 1 && item.at("count").get<double>() <= 128,
            PlanError::ResourceLimit, "count: expected 1..128 new copies");
        requirePlan(duplicateSelection(scene, targets, item.at("count").get<std::size_t>(), planVector(item.at("step"),"step"), created, error), PlanError::InvalidValue);
    } else if (id == "entity.transform") {
        LevelTransform operation;
        operation.translation = planVector(item.at("translation"),"translation");
        operation.eulerDegrees = planVector(item.at("rotationDegrees"),"rotationDegrees");
        operation.scale = planVector(item.at("scale"),"scale");
        const auto space = text(item, "space"), pivot = text(item, "pivot");
        requirePlan((space == "world" || space == "local") && (pivot == "shared" || pivot == "individual"), PlanError::InvalidValue);
        operation.local = space == "local"; operation.individual = pivot == "individual";
        requirePlan(transformSelection(scene, targets, operation, error), PlanError::InvalidValue);
    } else if (id == "entity.arrange") {
        const auto axis = text(item, "axis"), mode = text(item, "mode");
        requirePlan((axis == "x" || axis == "y" || axis == "z") && (mode == "align" || mode == "distribute"), PlanError::InvalidValue);
        requirePlan(arrangeSelection(scene, targets, axis == "x" ? 0 : axis == "y" ? 1 : 2, mode == "distribute", error), PlanError::InvalidValue);
    } else if (id == "entity.reparent") {
        requirePlan(item.at("keepWorld").is_boolean(), PlanError::Schema);
        std::optional<Scene::Entity> parent;
        if (!item.at("parent").is_null()) {
            const auto parents = resolve(item.at("parent"));
            requirePlan(parents.size() == 1, PlanError::InvalidReference); parent = parents.front();
        }
        for (auto entity : selectionRoots(scene, targets))
            requirePlan(scene.setParent(entity, parent, item.at("keepWorld").get<bool>() ? Scene::Scene::AttachmentRule::KeepWorld : Scene::Scene::AttachmentRule::KeepLocal, &error), PlanError::InvalidValue);
    } else if (id == "entity.delete") {
        requirePlan(snapshot.includeSubtrees, PlanError::Forbidden);
        requirePlan(eraseTargets(scene, targets, error), PlanError::InvalidValue);
    } else if (id == "asset.instantiate") {
        requirePlan(!services.isPrefabDocument(), PlanError::Forbidden);
        const auto uuid = Core::Uuid::parse(text(item, "asset", 36));
        requirePlan(uuid && std::any_of(snapshot.assets.begin(), snapshot.assets.end(), [&](const auto& asset) { return asset.id == *uuid; }), PlanError::Forbidden);
        const auto* asset = assets.find(*uuid);
        requirePlan(asset && asset->status == Assets::AssetImportStatus::Ready, PlanError::InvalidReference);
        requirePlan(item.at("positions").is_array() && !item.at("positions").empty() && item.at("positions").size() <= 128, PlanError::ResourceLimit);
        std::error_code ec;
        const auto root = std::filesystem::canonical(project.assetsPath(), ec);
        requirePlan(!ec && below(std::filesystem::canonical(project.root()), root), PlanError::Forbidden);
        const auto path = std::filesystem::canonical(root / asset->relativePath, ec);
        requirePlan(!ec && below(root, path), PlanError::Forbidden);
        guardFile(files, root, project.assetsPath() / asset->relativePath);
        std::optional<Scene::Prefab> prefab;
        if (asset->type == Assets::AssetType::Prefab) prefab = Scene::PrefabSerializer::load(path, error);
        else if (asset->type == Assets::AssetType::Model) {
            const auto cacheRoot = std::filesystem::canonical(project.cachePath(), ec);
            requirePlan(!ec && below(std::filesystem::canonical(project.root()), cacheRoot), PlanError::Forbidden);
            const auto cache = std::filesystem::canonical(cacheRoot / asset->cachePath, ec);
            requirePlan(!ec && below(cacheRoot, cache), PlanError::Forbidden);
            guardFile(files, cacheRoot, project.cachePath() / asset->cachePath);
            const auto model = Assets::loadCurrentModel(root, cacheRoot, *asset, error);
            if (model) {
                for (const auto& [input, hash] : model->inputs) guardFile(files, root, project.assetsPath() / Core::pathFromUtf8(input));
                prefab = Assets::modelPrefab(*model, error);
            }
        } else throw InvalidPlan{PlanError::Forbidden};
        requirePlan(prefab.has_value(), PlanError::InvalidReference);
        requirePlan(filesMatch(files), PlanError::Stale);
        std::vector<PrefabPlacement> placements;
        for (const auto& position : item.at("positions")) placements.push_back({0, planVector(position,"positions entry")});
        requirePlan(placePrefabs(scene, {*prefab}, placements, created, error), PlanError::InvalidValue);
        guards.emplace(*uuid, assetSignature(*asset));
    } else {
        const auto component = text(item, "component", 64);
        requirePlan(std::find(componentWhitelist.begin(), componentWhitelist.end(), component) != componentWhitelist.end(), PlanError::Forbidden);
        const auto* descriptor = ReflectionRegistry::findComponent(component);
        requirePlan(descriptor != nullptr, PlanError::Forbidden);
        for (auto entity : targets) {
            if (id == "entity.set_property") {
                const auto field = text(item, "property", 64);
                const auto* property = descriptor->findProperty(field);
                requirePlan(property && descriptor->contains(scene, entity), PlanError::InvalidReference);
                const auto value = propertyValue(item.at("value"), *property, snapshot, assets);
                if (component == "Transform") {
                    auto transform = scene.getComponent<Scene::TransformComponent>(entity);
                    requirePlan(property->write(&transform, value) && scene.setTransform(entity, transform), PlanError::InvalidValue);
                } else requirePlan(property->write(descriptor->write(scene, entity), value), PlanError::InvalidValue);
            } else {
                const bool add = id == "component.add";
                requirePlan(add != descriptor->contains(scene, entity) && (add || component != "Transform"), PlanError::InvalidReference);
                requirePlan(add ? descriptor->add(scene, entity) : descriptor->remove(scene, entity), PlanError::InvalidValue);
            }
        }
    }
    if (!created.empty()) {
        receipt.selectCreated = true;
        const auto local = text(item, "localId", 64);
        requirePlan(local.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") == std::string::npos
            && !std::isdigit(static_cast<unsigned char>(local.front())) && !locals.contains(local) && !groups.contains(local), PlanError::InvalidReference);
        groups.emplace(local, created);
        if (created.size() == 1) locals.emplace(local, created.front());
        for (auto entity : created) receipt.createdRoots.push_back(entity.id);
    }
    std::set<Core::Uuid> ids;
    for (auto entity : before.borrowEntities()) ids.insert(entity.id);
    for (auto entity : scene.borrowEntities()) ids.insert(entity.id);
    std::size_t previewBytes = 0;
    for (const auto& change : changes) previewBytes += change.before.size() + change.after.size();
    for (auto uuid : ids) {
        const auto oldValue = entityPreview(before, {uuid}), newValue = entityPreview(scene, {uuid});
        if (oldValue == newValue) continue;
        if (scene.isAlive({uuid})) {
            const auto guardAsset = [&](Core::Uuid assetId) {
                if (!assetId.isValid()) return;
                const auto* asset = assets.find(assetId);
                requirePlan(asset && asset->status != Assets::AssetImportStatus::Missing && asset->status != Assets::AssetImportStatus::Failed, PlanError::InvalidReference);
                guards.emplace(assetId, assetSignature(*asset));
                if (const auto* owner = Assets::modelResourceOwner(assets, assetId)) guards.emplace(owner->id, assetSignature(*owner));
            };
            for (const auto& component : ReflectionRegistry::components()) if (component.contains(scene, {uuid}))
                for (const auto& property : component.properties) {
                    const auto value = property.read(component.read(scene, {uuid}));
                    if (property.type == PropertyType::AssetReference) guardAsset(std::get<Core::Uuid>(value));
                    if (property.type == PropertyType::AssetArray) for (auto assetId : std::get<std::vector<Core::Uuid>>(value)) guardAsset(assetId);
                }
            if (scene.hasComponent<Scene::ScriptComponent>({uuid}))for(auto assetId:Assets::scriptComponentDependencies(scene.getComponent<Scene::ScriptComponent>({uuid})))guardAsset(assetId);
            if (scene.hasComponent<Scene::ScriptComponent>({uuid}))
                for (const auto* script : scene.getComponent<Scene::ScriptComponent>({uuid}).instances())
                for (const auto& [name, value] : script->parameters)
                    if (const auto* assetId = std::get_if<Core::Uuid>(&value)) guardAsset(*assetId);
        }
        requirePlan(++affectedCount <= maxBatchEntities, PlanError::ResourceLimit);
        previewBytes += oldValue.size() + newValue.size();
        requirePlan(previewBytes <= 16 * 1024 * 1024, PlanError::ResourceLimit);
        changes.push_back({id, uuid, {}, {}, oldValue, newValue});
    }
    return true;
}
}
