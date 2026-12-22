#include <Arc/Scene/Prefab.h>
#include <set>

TEST_CASE("AI command schema prompt and host share all command field definitions", "[editor-ai][assistant-contract]")
{
    using namespace Arc::Editor::Assistant;
    const auto schema=PlanJson::parse(assistantOutputSchema());
    CHECK(schema["additionalProperties"]==false);CHECK(schema["properties"]["version"]["enum"]==PlanJson::array({1}));
    CHECK(schema["required"]==PlanJson::array({"commands","explanation","version"}));
    const auto instructions=assistantInstructions();const auto names=commandWhitelist();CHECK(names.size()==16);
    std::set<std::string> schemaNames;PlanFixture fixture;
    for(const auto& variant:schema["properties"]["commands"]["items"]["anyOf"]) {
        const auto& fields=variant["properties"];const auto id=fields["id"]["enum"][0].get<std::string>();
        schemaNames.insert(id);CHECK(instructions.find(id+":")!=std::string::npos);CHECK(variant["additionalProperties"]==false);
        CHECK(variant["required"].size()==fields.size());
        PlanJson command;for(const auto& [field,type]:fields.items())command[field]=field=="id"?id:"placeholder";
        for(const auto& [field,type]:fields.items()) {
            (void)type;if(field=="id" || field=="entity" || field=="entities" || field=="script" || field=="path" || field=="instance")continue;
            auto missing=command;missing.erase(field);const auto rejected=fixture.prepare(PlanJson::array({missing}));
            REQUIRE_FALSE(rejected);CHECK(rejected.diagnostic.code==PlanError::Schema);CHECK(rejected.diagnostic.message.find("Missing required fields:")!=std::string::npos);
        }
    }
    CHECK(std::set<std::string>(names.begin(),names.end())==schemaNames);
    auto unknown=fixture.prepare(PlanJson::array({{{"id","propose-patrol-script"},{"path","Assets/Scripts/New.lua"},{"text","return {}"}}}));
    REQUIRE_FALSE(unknown);CHECK(unknown.diagnostic.code==PlanError::Forbidden);
    const auto incomplete=fixture.raw(R"({"commands":[]})");REQUIRE_FALSE(incomplete);CHECK(incomplete.diagnostic.message.find("version")!=std::string::npos);
    CHECK(PlanJson::parse(assistantOutputSchema(true))["properties"]["commands"]["maxItems"]==0);
    CHECK(fixture.services.commandHistory().undoCount()==0);
}

TEST_CASE("AI assistant reviews strict schema and JSON object requests according to explicit model capability", "[editor-ai][assistant-contract]")
{
    using namespace Arc;
    struct Capture final:AI::IAIProvider {
        AI::AIRequest seen;AI::MockProvider mock;
        AI::ProviderCapabilities capabilities()const override{return {true,true,true,true};}
        AI::Submission submit(AI::AIRequest request)override {
            seen=request;request.format=AI::OutputFormat::Text;request.outputSchema.clear();return mock.submit(std::move(request));
        }
        std::vector<AI::AIEvent> poll()override{return mock.poll();}
        bool cancel(AI::RequestId id)override{return mock.cancel(id);}
        void shutdown()override{mock.shutdown();}
    };
    for(auto format:{AI::OutputFormat::JsonSchema,AI::OutputFormat::JsonObject,AI::OutputFormat::Text}) {
        PlanFixture fixture;auto provider=std::make_shared<Capture>();
        Editor::Assistant::AssistantSession session([&](const auto&)->std::shared_ptr<AI::IAIProvider>{return provider;},[]{return std::chrono::steady_clock::now();},{},false);
        AI::AIConfiguration config;AI::ProviderDefinition definition;definition.id="test";definition.kind=AI::ProviderKind::Mock;definition.model="fixture";definition.responseFormat=format;
        config.providers["test"]=definition;config.capabilities["editor.plan"]="test";config.policy.inputTokenAllowance=65536;
        REQUIRE(session.configure(config));REQUIRE(session.review(fixture.project,fixture.services,fixture.assets,fixture.scope,"生成脚本",1024,AI::Milliseconds{30000},false,{},false,Editor::Assistant::RequestIntent::Edit));
        const auto review=session.reviewedInput();CHECK(review.find("response_format=")!=std::string::npos);
        REQUIRE(provider->mock.enqueueScript({{{AI::Milliseconds{0},AI::TextDelta{R"({"version":1,"commands":[],"explanation":"中文说明"})"}}, {AI::Milliseconds{0},AI::MockCompletion{}}}}));
        REQUIRE(session.sendReviewed(fixture.project,fixture.services,fixture.assets));session.tick(fixture.project,fixture.services,fixture.assets);
        CHECK(provider->seen.format==format);
        CHECK(provider->seen.outputSchema==(format==AI::OutputFormat::JsonSchema?Editor::Assistant::assistantOutputSchema():std::string{}));
        CHECK(session.state()==Editor::Assistant::SessionState::Explained);CHECK(fixture.services.commandHistory().undoCount()==0);
    }
}

namespace {
PlanJson copyPlan(const PlanFixture& fixture, unsigned count = 10)
{
    return {{"id", "entity.duplicate"}, {"entities", PlanJson::array({fixture.entity.id.toString()})},
        {"count", count}, {"step", {1.2, 0, 0}}, {"localId", "copies"}};
}
PlanJson relativePlan(PlanJson entities)
{
    return {{"id", "entity.transform"}, {"entities", entities}, {"translation", {0, 0, 0}},
        {"rotationDegrees", {45, 0, 0}}, {"scale", {1, 1, 1}}, {"space", "world"}, {"pivot", "individual"}};
}
}

TEST_CASE("AI one-command batch copy preserves subtrees components and script references", "[editor-ai][assistant-expansion]")
{
    using namespace Arc;
    PlanFixture fixture; fixture.scope.includeSubtrees = true;
    auto& scene = fixture.services.editScene();
    const auto child = scene.createEntity("Child"), external = scene.createEntity("External");
    REQUIRE(scene.setParent(child, fixture.entity));
    scene.addComponent<Scene::BoxCollider2DComponent>(fixture.entity).friction = .7F;
    const auto scriptId = fixture.assets.registerAsset(Assets::AssetType::Script, "Scripts/shared.lua"); REQUIRE(scriptId);
    auto& script = scene.addComponent<Scene::ScriptComponent>(fixture.entity); script.scriptAsset = *scriptId;
    script.parameters["selfChild"] = Scene::EntityReference{child.id};
    script.parameters["external"] = Scene::EntityReference{external.id}; script.parameters["speed"] = 7.F;
    scene.addComponent<Scene::SpriteComponent>(child).tint = {.2, .3, .4, 1};
    REQUIRE(fixture.services.selectEntity(fixture.entity));
    const auto before = Scene::SceneSerializer::serialize(scene);
    auto result = fixture.prepare(PlanJson::array({copyPlan(fixture)})); INFO(result.diagnostic.message); REQUIRE(result);
    REQUIRE(result.plan->changes().size() == 20);
    CHECK(Scene::SceneSerializer::serialize(scene) == before);
    const auto receipt = result.plan->receipt(); REQUIRE(receipt->createdRoots.size() == 10);
    CHECK(receipt->state == Editor::Assistant::ExecutionState::Preview);
    CHECK(result.plan->apply(fixture.project, fixture.services, false).code == Editor::Assistant::PlanError::ConfirmationRequired);
    REQUIRE(result.plan->apply(fixture.project, fixture.services, true).code == Editor::Assistant::PlanError::None);
    CHECK(scene.entityCount() == 23); CHECK(fixture.services.commandHistory().undoCount() == 1);
    CHECK(receipt->state == Editor::Assistant::ExecutionState::Applied);
    for (std::size_t i = 0; i < 10; ++i) {
        const Scene::Entity copy{receipt->createdRoots[i]};
        CHECK(scene.getComponent<Scene::BoxCollider2DComponent>(copy).friction == .7F);
        const auto& copied = scene.getComponent<Scene::ScriptComponent>(copy);
        CHECK(copied.scriptAsset == *scriptId); CHECK(std::get<double>(copied.parameters.at("speed")) == 7.0);
        const auto childId = std::get<Scene::EntityReference>(copied.parameters.at("selfChild")).id;
        CHECK(childId != child.id); CHECK(scene.isAlive({childId}));
        CHECK(scene.getComponent<Scene::TransformComponent>({childId}).parent == copy.id);
        CHECK(scene.hasComponent<Scene::SpriteComponent>({childId}));
        CHECK(std::get<Scene::EntityReference>(copied.parameters.at("external")).id == external.id);
        CHECK(std::abs(scene.getComponent<Scene::TransformComponent>(copy).translation.x - 1.2F * static_cast<float>(i + 1)) < 1e-5F);
    }
    CHECK_FALSE(std::filesystem::exists(fixture.project.scriptsPath() / "shared.lua")); // References copied, no file writes.
    const auto after = Scene::SceneSerializer::serialize(scene);
    REQUIRE(fixture.services.undo()); CHECK(Scene::SceneSerializer::serialize(scene) == before);
    CHECK(receipt->state == Editor::Assistant::ExecutionState::Undone);
    CHECK(fixture.services.selectedEntity() == fixture.entity);
    REQUIRE(fixture.services.redo()); CHECK(Scene::SceneSerializer::serialize(scene) == after);
    CHECK(receipt->state == Editor::Assistant::ExecutionState::Applied);
}

TEST_CASE("AI expanded plans enforce scope aliases resource budgets and stale subtrees", "[editor-ai][assistant-expansion]")
{
    using namespace Arc;
    PlanFixture fixture;
    auto copy = copyPlan(fixture);
    CHECK_FALSE(fixture.prepare(PlanJson::array({copy}))); // Subtree permission is explicit.
    fixture.scope.includeSubtrees = true;
    const auto before = Scene::SceneSerializer::serialize(fixture.services.editScene());
    for (const auto count : {0, 129, -1}) { auto invalid = copy; invalid["count"] = count; CHECK_FALSE(fixture.prepare(PlanJson::array({invalid}))); }
    auto hidden = copy; hidden["entities"] = PlanJson::array({Core::Uuid::generate().toString()});
    CHECK_FALSE(fixture.prepare(PlanJson::array({hidden})));
    auto later = relativePlan(PlanJson::array({"copies"})); CHECK_FALSE(fixture.prepare(PlanJson::array({later, copy})));
    CHECK_FALSE(fixture.prepare(PlanJson::array({copy, copy})));
    CHECK(fixture.prepare(PlanJson::array({copy, later})));
    auto invalidComponent = PlanJson{{"id", "component.add"}, {"entities", PlanJson::array({"copies"})}, {"component", "project.Custom"}};
    CHECK_FALSE(fixture.prepare(PlanJson::array({copy, invalidComponent})));
    CHECK(Scene::SceneSerializer::serialize(fixture.services.editScene()) == before);
    const auto child = fixture.services.editScene().createEntity("hidden child"); REQUIRE(fixture.services.editScene().setParent(child, fixture.entity));
    auto snapshot = fixture.context();
    fixture.services.editScene().setEntityName(child, "changed while waiting");
    AI::AIResponse response; response.text = PlanJson{{"version", 1}, {"commands", PlanJson::array({copy})}}.dump();
    CHECK_FALSE(Editor::Assistant::preparePlan(response, snapshot, fixture.project, fixture.services, fixture.assets));
}

TEST_CASE("AI batch transform repeats relatively and reparent delete are atomic and undoable", "[editor-ai][assistant-expansion]")
{
    using namespace Arc;
    PlanFixture fixture; fixture.scope.includeSubtrees = true;
    auto& scene = fixture.services.editScene(); const auto parent = scene.createEntity("Parent");
    fixture.scope.entities.push_back(parent);
    const auto root = fixture.entity.id.toString(), targetParent = parent.id.toString();
    auto rotation = relativePlan(PlanJson::array({root}));
    for (int i = 0; i < 4; ++i) {
        auto plan = fixture.prepare(PlanJson::array({rotation})); REQUIRE(plan);
        REQUIRE(plan.plan->apply(fixture.project, fixture.services, true).code == Editor::Assistant::PlanError::None);
    }
    CHECK(std::abs(scene.getComponent<Scene::TransformComponent>(fixture.entity).rotation.w) < 1e-5F);
    scene.getComponent<Scene::TransformComponent>(parent).translation.x = 5;
    const auto world = scene.worldTransform(fixture.entity);
    auto reparent = PlanJson{{"id", "entity.reparent"}, {"entities", {root}}, {"parent", targetParent}, {"keepWorld", true}};
    auto plan = fixture.prepare(PlanJson::array({reparent})); INFO(plan.diagnostic.message); REQUIRE(plan);
    REQUIRE(plan.plan->apply(fixture.project, fixture.services, true).code == Editor::Assistant::PlanError::None);
    CHECK(scene.worldTransform(fixture.entity) == world);
    auto cycle = reparent; cycle["entities"] = PlanJson::array({targetParent}); cycle["parent"] = root;
    CHECK_FALSE(fixture.prepare(PlanJson::array({cycle})));
    const auto before = Scene::SceneSerializer::serialize(scene);
    auto remove = PlanJson{{"id", "entity.delete"}, {"entities", {targetParent}}};
    auto deletion = fixture.prepare(PlanJson::array({remove})); REQUIRE(deletion); REQUIRE(deletion.plan->changes().size() == 2);
    for (const auto& change : deletion.plan->changes()) CHECK(change.after == "null");
    REQUIRE(deletion.plan->apply(fixture.project, fixture.services, true).code == Editor::Assistant::PlanError::None);
    CHECK(scene.entityCount() == 0); REQUIRE(fixture.services.undo()); CHECK(Scene::SceneSerializer::serialize(scene) == before);
}

TEST_CASE("AI batch properties and arrangement validate all targets before commit", "[editor-ai][assistant-expansion]")
{
    using namespace Arc;
    PlanFixture fixture; fixture.scope.includeSubtrees = true;
    auto plan = fixture.prepare(PlanJson::array({copyPlan(fixture, 3),
        PlanJson{{"id", "entity.set_property"}, {"entities", {"copies"}}, {"component", "Sprite"}, {"property", "layer"}, {"value", 8}},
        PlanJson{{"id", "entity.arrange"}, {"entities", {"copies"}}, {"axis", "y"}, {"mode", "align"}}}));
    INFO(plan.diagnostic.message); REQUIRE(plan);
    REQUIRE(plan.plan->apply(fixture.project, fixture.services, true).code == Editor::Assistant::PlanError::None);
    for (auto uuid : plan.plan->receipt()->createdRoots)
        CHECK(fixture.services.editScene().getComponent<Scene::SpriteComponent>({uuid}).layer == 8);
    auto invalid = fixture.prepare(PlanJson::array({PlanJson{{"id", "component.add"}, {"entities", {fixture.entity.id.toString()}}, {"component", "RigidBody3D"}},
        PlanJson{{"id", "component.add"}, {"entities", {fixture.entity.id.toString()}}, {"component", "RigidBody2D"}}}));
    CHECK_FALSE(invalid); CHECK_FALSE(fixture.services.editScene().hasComponent<Scene::RigidBody3DComponent>(fixture.entity));
}

TEST_CASE("AI prefab instantiation is confined guards source changes and preserves shared script assets", "[editor-ai][assistant-expansion]")
{
    using namespace Arc;
    PlanFixture fixture; std::string error;
    auto prefab = Scene::Prefab::capture(fixture.services.editScene(), fixture.entity, error); REQUIRE(prefab);
    const auto file = fixture.project.assetsPath() / "Copy.arcprefab";
    REQUIRE(Scene::PrefabSerializer::save(*prefab, file, error));
    const auto asset = fixture.assets.registerAsset(Assets::AssetType::Prefab, "Copy.arcprefab"); REQUIRE(asset);
    REQUIRE(fixture.assets.setImportStatus(*asset, Assets::AssetImportStatus::Ready)); fixture.scope.assets.push_back(*asset);
    const auto command = PlanJson{{"id", "asset.instantiate"}, {"asset", asset->toString()}, {"positions", {{2, 0, 0}, {4, 0, 0}}}, {"localId", "instances"}};
    SECTION("apply undo redo") {
        auto result = fixture.prepare(PlanJson::array({command})); INFO(result.diagnostic.message); REQUIRE(result);
        REQUIRE(result.plan->receipt()->createdRoots.size() == 2);
        REQUIRE(result.plan->apply(fixture.project, fixture.services, true).code == Editor::Assistant::PlanError::None);
        CHECK(fixture.services.editScene().entityCount() == 3); REQUIRE(fixture.services.undo()); REQUIRE(fixture.services.redo());
    }
    SECTION("source changed without watcher metadata update") {
        auto result = fixture.prepare(PlanJson::array({command})); REQUIRE(result);
        std::ofstream(file, std::ios::app) << "\n ";
        CHECK(result.plan->apply(fixture.project, fixture.services, true).code == Editor::Assistant::PlanError::Stale);
        CHECK(fixture.services.editScene().entityCount() == 1);
    }
    SECTION("out of project source") {
        REQUIRE(fixture.assets.updatePath(*asset, "../Outside.arcprefab") == false);
        auto unshared = command; unshared["asset"] = Core::Uuid::generate().toString();
        CHECK_FALSE(fixture.prepare(PlanJson::array({unshared})));
    }
}

TEST_CASE("AI conversations carry execution results revalidate current state and isolate switches", "[editor-ai][assistant-expansion]")
{
    using namespace Arc;
    SessionFixture fixture; fixture.scope.includeSubtrees = true;
    const auto response = PlanJson{{"version", 1}, {"commands", PlanJson::array({copyPlan(fixture, 1)})}}.dump();
    REQUIRE(fixture.mock->enqueueScript({{{AI::Milliseconds{100}, AI::TextDelta{response}}, {AI::Milliseconds{100}, AI::MockCompletion{}}}}));
    fixture.send(); fixture.advance(); REQUIRE(fixture.session.plan());
    REQUIRE(fixture.session.apply(fixture.project, fixture.services, true).code == Editor::Assistant::PlanError::None);
    const auto copy = fixture.session.plan()->receipt()->createdRoots.front();
    const auto first = fixture.session.conversations().activeId();
    fixture.services.editScene().getComponent<Scene::TransformComponent>({copy}).translation.x = 42;
    Editor::Assistant::ContextScope scope; scope.includeSubtrees = true;
    REQUIRE(fixture.session.review(fixture.project, fixture.services, fixture.assets, scope, "Again, same spacing", 1024, AI::Milliseconds{30000}, true));
    auto input = fixture.session.reviewedInput();
    CHECK(input.find(copy.toString()) != std::string::npos); CHECK(input.find("42.0") != std::string::npos);
    CHECK(input.find("applied") != std::string::npos); CHECK(input.find("1.2") != std::string::npos);
    REQUIRE(fixture.session.newConversation("Second"));
    REQUIRE(fixture.session.review(fixture.project, fixture.services, fixture.assets, scope, "What happened?", 1024, AI::Milliseconds{30000}, true));
    CHECK(fixture.session.reviewedInput().find(copy.toString()) == std::string::npos);
    REQUIRE(fixture.session.switchConversation(first));
    // Restore the manually edited value so Undo's scene precondition is valid.
    fixture.services.editScene().getComponent<Scene::TransformComponent>({copy}).translation.x = 1.2F;
    REQUIRE(fixture.services.undo());
    REQUIRE(fixture.session.review(fixture.project, fixture.services, fixture.assets, scope, "Which ones?", 1024, AI::Milliseconds{30000}, true));
    CHECK(fixture.session.reviewedInput().find("undone") != std::string::npos);
    REQUIRE(fixture.services.redo());
    CHECK(Editor::Assistant::conversationData(fixture.session.conversations(), fixture.services.editScene()).find("applied") != std::string::npos);
    REQUIRE(fixture.session.conversations().rename("Renamed"));
    fixture.session.clearConversation(); CHECK(fixture.session.conversations().active()->turns.empty());
    CHECK(fixture.services.editScene().isAlive({copy}));
    REQUIRE(fixture.services.newScene()); fixture.session.bindConversations(fixture.project, fixture.services);
    CHECK_FALSE(fixture.session.switchConversation(first));
}

TEST_CASE("AI conversation cancellation and credential exclusion never become applied history", "[editor-ai][assistant-expansion]")
{
    using namespace Arc;
    SessionFixture fixture; fixture.enqueue("Delayed", 500); fixture.send();
    REQUIRE(fixture.session.newConversation("Other")); fixture.advance(600);
    CHECK_FALSE(fixture.session.plan()); CHECK(fixture.services.editScene().entityName(fixture.entity) == "Before");
    const auto& turns = fixture.session.conversations().conversations().front().turns;
    REQUIRE(turns.size() == 1); CHECK(Editor::Assistant::turnStatus(*turns.front()) == "cancelled");
    auto turn = fixture.session.conversations().append("api_key=sk-do-not-retain"); REQUIRE(turn);
    CHECK(turn->intent.find("sk-do-not-retain") == std::string::npos);
    for (int i = 0; i < 40; ++i) REQUIRE(fixture.session.conversations().append("hello"));
    CHECK(fixture.session.conversations().active()->turns.size() == 32);
}

TEST_CASE("AI project preferences persist explicitly validate identity and clear without directory removal", "[editor-ai][assistant-expansion]")
{
    using namespace Arc;
    AssistantFixture fixture;
    REQUIRE(Editor::Assistant::saveProjectMemory(fixture.project, "Default spacing 1.2; names Player_01"));
    const auto notes = Editor::Assistant::loadProjectMemory(fixture.project); REQUIRE(notes);
    CHECK(*notes == "Default spacing 1.2; names Player_01");
    CHECK_FALSE(Editor::Assistant::saveProjectMemory(fixture.project, "api_key=sk-secret"));
    CHECK_FALSE(Editor::Assistant::saveProjectMemory(fixture.project, std::string(8193, 'a')));
    CHECK(Editor::Assistant::loadProjectMemory(fixture.project) == notes);
    auto otherDefinition = fixture.definition; otherDefinition.projectId = Core::Uuid::generate();
    Project::ProjectContext other(otherDefinition, fixture.project.projectFile());
    CHECK_FALSE(Editor::Assistant::loadProjectMemory(other));
    REQUIRE(Editor::Assistant::saveProjectMemory(fixture.project, ""));
    CHECK(Editor::Assistant::loadProjectMemory(fixture.project) == std::optional<std::string>{""});
    CHECK(std::filesystem::is_directory(fixture.project.settingsPath()));
}

TEST_CASE("AI reflected builtin arrays validate assets types and entire batch before commit", "[editor-ai][assistant-expansion]")
{
    using namespace Arc;
    PlanFixture fixture;
    fixture.services.editScene().addComponent<Scene::MeshRendererComponent>(fixture.entity).enabled=false;
    const auto material=fixture.assets.registerAsset(Assets::AssetType::Material,"Materials/a.material"); REQUIRE(material);
    const auto texture=fixture.assets.registerAsset(Assets::AssetType::Texture,"Textures/b.png"); REQUIRE(texture);
    fixture.scope.assets={*material,*texture};
    auto result=fixture.prepare(PlanJson::array({fixture.property("MeshRenderer","materials",PlanJson::array({material->toString(),nullptr}))}));
    INFO(result.diagnostic.message); REQUIRE(result);
    REQUIRE(result.plan->apply(fixture.project,fixture.services,true).code==Editor::Assistant::PlanError::None);
    CHECK(fixture.services.editScene().getComponent<Scene::MeshRendererComponent>(fixture.entity).materials==std::vector<Core::Uuid>{*material,Core::Uuid{}});
    CHECK_FALSE(fixture.prepare(PlanJson::array({fixture.property("MeshRenderer","materials",PlanJson::array({texture->toString()}))})));
    CHECK_FALSE(fixture.prepare(PlanJson::array({fixture.property("MeshRenderer","materials",PlanJson::array({Core::Uuid::generate().toString()}))})));
    auto context=Editor::Assistant::captureContext(fixture.project,fixture.services,fixture.assets,fixture.scope); REQUIRE(context);
    const auto json=PlanJson::parse(Editor::Assistant::assistantContextJson(*context.snapshot));
    CHECK(json["entities"][0]["components"]["MeshRenderer"]["materials"][1].is_null());
}

TEST_CASE("AI model reset preserves conversation book and cancels its pending turn", "[editor-ai][assistant-expansion]")
{
    using namespace Arc;
    AssistantFixture fixture; auto book=std::make_shared<Editor::Assistant::ConversationBook>();
    auto mock=std::make_shared<AI::MockProvider>();
    AI::AIConfiguration config; AI::ProviderDefinition provider; provider.id="offline"; provider.kind=AI::ProviderKind::Mock; provider.model="reset";
    config.providers[provider.id]=provider; config.capabilities["editor.plan"]=provider.id;
    Core::Uuid conversation;
    {
        Editor::Assistant::AssistantSession session([mock](const auto&)->std::shared_ptr<AI::IAIProvider>{return mock;}, []{return std::chrono::steady_clock::now();},book,false);
        REQUIRE(session.configure(config)); REQUIRE(session.review(fixture.project,fixture.services,fixture.assets,{},"Create a marker"));
        REQUIRE(session.sendReviewed(fixture.project,fixture.services,fixture.assets));
        conversation=book->activeId(); REQUIRE(book->active()->turns.size()==1); CHECK(book->active()->turns[0]->status=="waiting");
    }
    CHECK(book->active()->turns[0]->status=="cancelled");
    Editor::Assistant::AssistantSession replacement({},[]{return std::chrono::steady_clock::now();},book,false);
    replacement.bindConversations(fixture.project,fixture.services);
    CHECK(book->activeId()==conversation); CHECK(book->active()->turns.size()==1);
}

TEST_CASE("AI oversized reflected arrays fail input review without throwing or sending", "[editor-ai][assistant-expansion]")
{
    using namespace Arc;
    SessionFixture fixture;
    for(int i=0;i<16;++i) {
        auto entity=fixture.services.editScene().createEntity("Array owner");
        fixture.services.editScene().addComponent<Scene::MeshRendererComponent>(entity).materials.resize(1024);
        fixture.scope.entities.push_back(entity);
    }
    CHECK_FALSE(fixture.session.review(fixture.project,fixture.services,fixture.assets,fixture.scope,"Explain"));
    CHECK(fixture.session.state()==Editor::Assistant::SessionState::Failed);
    CHECK(fixture.session.diagnostics().empty());
}

TEST_CASE("AI script proposal followed by duplication survives watcher metadata across undo redo", "[editor-ai][assistant-expansion]")
{
    using namespace Arc;
    PlanFixture fixture; fixture.scope.includeSubtrees=true;
    const auto path=fixture.project.scriptsPath()/"Existing.lua"; std::ofstream(path)<<"return {}\n";
    const auto script=fixture.assets.registerAsset(Assets::AssetType::Script,"Scripts/Existing.lua"); REQUIRE(script);
    fixture.scope.assets.push_back(*script);
    fixture.services.editScene().addComponent<Scene::ScriptComponent>(fixture.entity).scriptAsset=*script;
    auto result=fixture.prepare(PlanJson::array({PlanJson{{"id","script.propose"},{"script",script->toString()},{"text","return { update = function(self, dt) end }\n"}},copyPlan(fixture,1)}));
    INFO(result.diagnostic.message); REQUIRE(result);
    REQUIRE(result.plan->apply(fixture.project,fixture.services,true).code==Editor::Assistant::PlanError::None);
    REQUIRE(fixture.assets.setImportArtifact(*script,std::string(64,'b'),"Scripts/compiled.bin",{}));
    REQUIRE(fixture.services.undo()); CHECK(fixture.services.editScene().entityCount()==1);
    REQUIRE(fixture.services.redo()); CHECK(fixture.services.editScene().entityCount()==2);
    CHECK(result.plan->receipt()->operations.find("function(self") == std::string::npos);
}

TEST_CASE("AI schema diagnostics identify required fields vectors and target arrays without echoing unknown data", "[editor-ai][assistant-chat]")
{
    using namespace Arc::Editor::Assistant;
    PlanFixture fixture;fixture.scope.includeSubtrees=true;
    auto command=copyPlan(fixture);command.erase("localId");
    auto result=fixture.prepare(PlanJson::array({command}));REQUIRE_FALSE(result);
    CHECK(result.diagnostic.code==PlanError::Schema);CHECK(result.diagnostic.command==0);
    CHECK(result.diagnostic.message=="Missing required fields: localId");
    command=copyPlan(fixture);command["entities"]=fixture.entity.id.toString();
    result=fixture.prepare(PlanJson::array({command}));REQUIRE_FALSE(result);CHECK(result.diagnostic.message.find("entities:")!=std::string::npos);
    command=copyPlan(fixture);command["step"]=PlanJson::array({1,0});
    result=fixture.prepare(PlanJson::array({command}));REQUIRE_FALSE(result);CHECK(result.diagnostic.message=="step: expected [x,y,z]");
    command=copyPlan(fixture);command["PRIVATE_RESPONSE_FIELD"]=true;
    result=fixture.prepare(PlanJson::array({command}));REQUIRE_FALSE(result);
    CHECK(result.diagnostic.message.find("allowed fields:")!=std::string::npos);
    CHECK(result.diagnostic.message.find("PRIVATE_RESPONSE_FIELD")==std::string::npos);
}

TEST_CASE("AI failure feedback survives conversation followups and explanation requests cannot edit", "[editor-ai][assistant-chat]")
{
    using namespace Arc;
    SessionFixture fixture; fixture.scope.includeSubtrees=true;
    auto invalid=copyPlan(fixture);invalid.erase("localId");
    const auto response=PlanJson{{"version",1},{"commands",PlanJson::array({invalid})}}.dump();
    REQUIRE(fixture.mock->enqueueScript({{{AI::Milliseconds{100},AI::TextDelta{response}},{AI::Milliseconds{100},AI::MockCompletion{}}}}));
    fixture.send();fixture.advance();
    REQUIRE(fixture.session.state()==Editor::Assistant::SessionState::Failed);
    const auto* failure=fixture.session.latestFailure();REQUIRE(failure);
    CHECK(failure->phase=="plan");CHECK(failure->code==3);CHECK(failure->command==0);CHECK(failure->message.find("localId")!=std::string::npos);
    CHECK(fixture.session.responseText()==response);
    const auto history=PlanJson::parse(Editor::Assistant::conversationData(fixture.session.conversations(),fixture.services.editScene()));
    CHECK(history[0]["hostFailure"]["command"]==1);CHECK(history[0]["hostFailure"]["message"]==failure->message);
    const auto sceneBefore=Scene::SceneSerializer::serialize(fixture.services.editScene());
    SECTION("faithful explanation") {
        REQUIRE(fixture.session.reviewFailure(fixture.project,fixture.services,fixture.assets));
        CHECK(fixture.session.reviewedInput().find("Missing required fields: localId")!=std::string::npos);
        CHECK(fixture.session.reviewedInput().find("EXPLANATION-ONLY")!=std::string::npos);
        const std::string explanation="第 1 条复制命令缺少 localId，未修改场景。";
        REQUIRE(fixture.mock->enqueueScript({{{AI::Milliseconds{100},AI::TextDelta{explanation}},{AI::Milliseconds{100},AI::MockCompletion{}}}}));
        REQUIRE(fixture.session.sendReviewed(fixture.project,fixture.services,fixture.assets));fixture.session.tick(fixture.project,fixture.services,fixture.assets);fixture.advance();
        CHECK(fixture.session.state()==Editor::Assistant::SessionState::Explained);
        CHECK_FALSE(fixture.session.plan());CHECK(fixture.session.replyText()==explanation);
        CHECK(fixture.session.conversations().active()->turns.back()->reply.find("localId")!=std::string::npos);
    }
    SECTION("model attempts to edit in explanation mode") {
        REQUIRE(fixture.session.reviewFailure(fixture.project,fixture.services,fixture.assets));
        const auto editing=PlanJson{{"version",1},{"commands",PlanJson::array({PlanJson{{"id","entity.create"},{"localId","forbidden"},{"name","Must not exist"}}})}}.dump();
        REQUIRE(fixture.mock->enqueueScript({{{AI::Milliseconds{100},AI::TextDelta{editing}},{AI::Milliseconds{100},AI::MockCompletion{}}}}));
        REQUIRE(fixture.session.sendReviewed(fixture.project,fixture.services,fixture.assets));fixture.session.tick(fixture.project,fixture.services,fixture.assets);fixture.advance();
        CHECK(fixture.session.state()==Editor::Assistant::SessionState::Explained);CHECK_FALSE(fixture.session.plan());
        CHECK(fixture.session.replyText()==editing);
        CHECK(fixture.session.apply(fixture.project,fixture.services,true).code==Editor::Assistant::PlanError::InvalidState);
    }
    CHECK(Scene::SceneSerializer::serialize(fixture.services.editScene())==sceneBefore);CHECK(fixture.services.commandHistory().undoCount()==0);
}

TEST_CASE("AI feedback keeps rejected model bodies out of shared history", "[editor-ai][assistant-chat]")
{
    using namespace Arc;
    SessionFixture fixture;
    const auto response=PlanJson{{"version",1},{"commands",PlanJson::array({fixture.rename()})},{"PRIVATE_UNSHARED_RESPONSE","private body must not be remembered"}}.dump();
    REQUIRE(fixture.mock->enqueueScript({{{AI::Milliseconds{100},AI::TextDelta{response}},{AI::Milliseconds{100},AI::MockCompletion{}}}}));
    fixture.send();fixture.advance();REQUIRE(fixture.session.latestFailure());
    const auto history=Editor::Assistant::conversationData(fixture.session.conversations(),fixture.services.editScene());
    CHECK(history.find("PRIVATE_UNSHARED_RESPONSE")==std::string::npos);
    CHECK(history.find("private body must not")==std::string::npos);
    CHECK(history.find("hostFailure")!=std::string::npos);
    fixture.session.cancel();CHECK(fixture.session.responseText().empty());
    REQUIRE(fixture.session.newConversation("Other"));CHECK_FALSE(fixture.session.latestFailure());
}

TEST_CASE("AI provider failure feedback reports safe category and HTTP status without private text", "[editor-ai][assistant-chat]")
{
    using namespace Arc;
    SessionFixture fixture;
    REQUIRE(fixture.mock->enqueueScript({{{AI::Milliseconds{100},AI::AIError{AI::ErrorCode::Authentication,"PRIVATE_PROVIDER_BODY",false,{},401}}}}));
    fixture.send();fixture.advance();REQUIRE(fixture.session.latestFailure());
    CHECK(fixture.session.latestFailure()->phase=="provider");CHECK(fixture.session.latestFailure()->code==3);
    CHECK(fixture.session.latestFailure()->message.find("authentication failed")!=std::string::npos);
    CHECK(fixture.session.latestFailure()->message.find("HTTP 401")!=std::string::npos);
    CHECK(fixture.session.status().find("PRIVATE_PROVIDER_BODY")==std::string::npos);
    CHECK(Arc::Editor::Assistant::conversationData(fixture.session.conversations(),fixture.services.editScene()).find("PRIVATE_PROVIDER_BODY")==std::string::npos);
    CHECK(fixture.services.commandHistory().undoCount()==0);
}

TEST_CASE("AI chat keeps credential troubleshooting words while excluding recognizable secret values", "[editor-ai][assistant-chat]")
{
    using namespace Arc::Editor::Assistant;
    CHECK_FALSE(containsCredentialValue("请检查 API Key 配置是否有效，不要发送密钥。"));
    CHECK(containsCredentialValue("api_key = secret-value"));
    CHECK(containsCredentialValue("api key: secret-value"));
    CHECK(containsCredentialValue("sk-do-not-retain"));
    SessionFixture fixture;
    const auto response=PlanJson{{"version",1},{"commands",PlanJson::array()},{"explanation","请检查 API Key 配置，不要把密钥发到会话中。"}}.dump();
    REQUIRE(fixture.mock->enqueueScript({{{Arc::AI::Milliseconds{100},Arc::AI::TextDelta{response}},{Arc::AI::Milliseconds{100},Arc::AI::MockCompletion{}}}}));
    fixture.send();fixture.advance();REQUIRE(fixture.session.state()==SessionState::Explained);
    CHECK(fixture.session.conversations().active()->turns.back()->reply.find("API Key")!=std::string::npos);
}

TEST_CASE("AI output truncation records original limits and scope before JSON validation", "[editor-ai][assistant-output]")
{
    using namespace Arc;
    SessionFixture fixture;
    REQUIRE(fixture.mock->enqueueScript({{{AI::Milliseconds{100},AI::TextDelta{"{\"version\":"}},
        {AI::Milliseconds{100},AI::MockCompletion{AI::FinishReason::OutputLimit,{200,4096}}}}}));
    REQUIRE(fixture.session.review(fixture.project,fixture.services,fixture.assets,fixture.scope,"写个脚本，让这个实体左右移动，初始向左",4096,AI::Milliseconds{30000},false,{},false,Editor::Assistant::RequestIntent::Edit));
    REQUIRE(fixture.session.sendReviewed(fixture.project,fixture.services,fixture.assets));fixture.session.tick(fixture.project,fixture.services,fixture.assets);fixture.advance();
    REQUIRE(fixture.session.latestFailure());const auto& failure=*fixture.session.latestFailure();
    CHECK(failure.code==1);CHECK(failure.finishReason=="length");CHECK(failure.outputLimit==4096);CHECK(failure.sharedEntities==1);CHECK(failure.sharedAssets==0);
    CHECK(failure.reportedOutputTokens==4096);CHECK(failure.message.find("output limit")!=std::string::npos);CHECK(failure.message.find("before JSON validation")!=std::string::npos);
    REQUIRE(fixture.session.reviewFailure(fixture.project,fixture.services,fixture.assets));
    const auto input=fixture.session.reviewedInput();CHECK(input.find("originalSharedEntities\":1")!=std::string::npos);
    CHECK(input.find("empty selected context HERE is intentional")!=std::string::npos);CHECK(input.find("Reply in Simplified Chinese")!=std::string::npos);
    CHECK(fixture.services.commandHistory().undoCount()==0);
}

TEST_CASE("AI assistant supports service default output and persists manual fallback across restart", "[editor-ai][assistant-output]")
{
    using namespace Arc;
    SessionFixture fixture;
    Editor::Assistant::AssistantPreferences prefs{8192,60,true};REQUIRE(Editor::Assistant::saveAssistantPreferences(fixture.project,prefs));
    CHECK(Editor::Assistant::loadAssistantPreferences(fixture.project)==prefs);
    auto invalid=prefs;invalid.outputTokens=1;CHECK_FALSE(Editor::Assistant::saveAssistantPreferences(fixture.project,invalid));
    CHECK(Editor::Assistant::loadAssistantPreferences(fixture.project)==prefs);
    REQUIRE(fixture.session.review(fixture.project,fixture.services,fixture.assets,fixture.scope,"说中文",8192,AI::Milliseconds{30000},false,{},true,Editor::Assistant::RequestIntent::Chat));
    CHECK(fixture.session.reviewedInput().find("max_tokens omitted")!=std::string::npos);
    const auto response=PlanJson{{"version",1},{"commands",PlanJson::array()},{"explanation","可以，继续用中文。"}}.dump();
    REQUIRE(fixture.mock->enqueueScript({{{AI::Milliseconds{100},AI::TextDelta{response}},
        {AI::Milliseconds{100},AI::MockCompletion{AI::FinishReason::Stop,{10,12000}}}}}));
    REQUIRE(fixture.session.sendReviewed(fixture.project,fixture.services,fixture.assets));fixture.session.tick(fixture.project,fixture.services,fixture.assets);fixture.advance();
    CHECK(fixture.session.state()==Editor::Assistant::SessionState::Explained);
}

TEST_CASE("AI script rules use the actual project directory and reject guessed IDs with useful reasons", "[editor-ai][assistant-output]")
{
    using namespace Arc;
    AssistantFixture fixture;auto definition=fixture.definition;definition.paths.scripts="Assets/Logic";
    Project::ProjectContext project(definition,fixture.project.projectFile());std::filesystem::create_directories(project.scriptsPath());
    const auto rules=PlanJson::parse(Editor::Assistant::assistantProjectRules(project));CHECK(rules["scriptsRoot"]=="Assets/Logic");
    CHECK(rules["newScriptPath"].get<std::string>().starts_with("Assets/Logic/AI_"));
    PlanFixture planFixture;
    auto unknown=planFixture.prepare(PlanJson::array({PlanJson{{"id","script.create"},{"text","return {}"}}}));
    REQUIRE_FALSE(unknown);CHECK(unknown.diagnostic.code==Editor::Assistant::PlanError::Forbidden);CHECK(unknown.diagnostic.message.find("script.propose")!=std::string::npos);
    auto script=planFixture.prepare(PlanJson::array({PlanJson{{"id","script.propose"},{"script",Core::Uuid::generate().toString()},{"text","return {}"}}}));
    REQUIRE_FALSE(script);CHECK(script.diagnostic.message.find("do not invent")!=std::string::npos);
}

TEST_CASE("AI proposed patrol preserves preview boundaries and moves left first only after normal Play", "[editor-ai][assistant-output]")
{
    using namespace Arc;
    PlanFixture fixture;const auto file=fixture.project.scriptsPath()/"Patrol.lua";std::ofstream(file)<<"return {}";
    const auto asset=fixture.assets.registerAsset(Assets::AssetType::Script,"Scripts/Patrol.lua");REQUIRE(asset);fixture.scope.assets.push_back(*asset);
    fixture.services.editScene().addComponent<Scene::ScriptComponent>(fixture.entity).scriptAsset=*asset;
    fixture.services.editScene().getComponent<Scene::TransformComponent>(fixture.entity).translation={10,3,2};
    const std::string source=R"lua(return {
  on_create=function(self) self.time=0; self.origin=Transform.get_local_position() end,
  update=function(self,dt)
    self.time=self.time+dt
    local p=self.origin
    Transform.set_local_position(Vec3(p.x-2*math.sin(self.time),p.y,p.z))
  end
})lua";
    auto result=fixture.prepare(PlanJson::array({PlanJson{{"id","script.propose"},{"script",asset->toString()},{"text",source}}}));INFO(result.diagnostic.message);REQUIRE(result);
    CHECK(Editor::Assistant::readAssistantScript(fixture.project,fixture.assets,*asset)=="return {}");
    REQUIRE(result.plan->apply(fixture.project,fixture.services,true).code==Editor::Assistant::PlanError::None);
    CHECK(fixture.services.editScene().getComponent<Scene::TransformComponent>(fixture.entity).translation.x==10);
    REQUIRE(fixture.services.enterPlayMode());REQUIRE(fixture.services.tickRuntime(.1));
    CHECK(fixture.services.runtimeScene()->getComponent<Scene::TransformComponent>(fixture.entity).translation.x<10);
    for(int i=0;i<40;++i)REQUIRE(fixture.services.tickRuntime(.1));
    const auto position=fixture.services.runtimeScene()->getComponent<Scene::TransformComponent>(fixture.entity).translation;
    CHECK(position.x>10);CHECK(position.y==3);CHECK(position.z==2);REQUIRE(fixture.services.stopPlayMode());
    CHECK(fixture.services.editScene().getComponent<Scene::TransformComponent>(fixture.entity).translation.x==10);
    REQUIRE(fixture.services.undo());CHECK(Editor::Assistant::readAssistantScript(fixture.project,fixture.assets,*asset)=="return {}");
    REQUIRE(fixture.services.redo());CHECK(Editor::Assistant::readAssistantScript(fixture.project,fixture.assets,*asset)==source);
}
