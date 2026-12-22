TEST_CASE("Script owner snapshots track component membership and Scene replacement", "[scene][script-index]")
{
    using namespace Arc::Scene;
    Scene scene;
    const auto b=scene.createEntityWithId({71,2}),a=scene.createEntityWithId({71,1});
    CHECK(scene.scriptEntities().empty());
    scene.addComponent<ScriptComponent>(b);
    scene.addComponent<ScriptComponent>(a);
    const std::vector<Entity> both{a,b};
    auto snapshot=scene.scriptEntities();CHECK(snapshot==both);
    REQUIRE(scene.removeComponent<ScriptComponent>(a));
    const std::vector<Entity> onlyB{b};CHECK(scene.scriptEntities()==onlyB);
    CHECK(snapshot==both); // An owned snapshot survives later component removal.
    scene.addComponent<ScriptComponent>(a);
    CHECK(scene.scriptEntities()==both);
    Scene copy(scene);
    REQUIRE(copy.removeComponent<ScriptComponent>(b));
    const std::vector<Entity> onlyA{a};CHECK(copy.scriptEntities()==onlyA);
    CHECK(scene.scriptEntities()==both);
    Scene moved(std::move(copy));CHECK(moved.scriptEntities()==onlyA);CHECK(copy.scriptEntities().empty());
    Scene assigned;const auto other=assigned.createEntity();assigned.addComponent<ScriptComponent>(other);
    REQUIRE(assigned.scriptEntities().size()==1);
    assigned=scene;CHECK(assigned.scriptEntities()==both);
    moved=std::move(assigned);CHECK(moved.scriptEntities()==both);CHECK(assigned.scriptEntities().empty());
    REQUIRE(scene.destroyEntity(b));CHECK(scene.scriptEntities()==onlyA);
    const auto replacement=scene.createEntityWithId(b.id);scene.addComponent<ScriptComponent>(replacement);
    CHECK(scene.scriptEntities()==both);
}

TEST_CASE("Script owner index recovers after allocation failure", "[scene][script-index]")
{
    using namespace Arc::Scene;
    Scene scene;
    const auto e=scene.createEntity();scene.addComponent<ScriptComponent>(e);
    bool failed=false;
    { SceneBaselineAllocations::FailScope fail(0);
      try { static_cast<void>(scene.scriptEntities()); }
      catch(const std::bad_alloc&) { failed=true; } }
    CHECK(failed);
    const auto owners=scene.scriptEntities();REQUIRE(owners.size()==1);CHECK(owners.front()==e);
}

TEST_CASE("Copied Scene scripts retain independent primary and additional parameters", "[scene][script-index]")
{
    using namespace Arc::Scene;
    Scene source;
    const auto e=source.createEntity();auto& scripts=source.addComponent<ScriptComponent>(e);
    scripts.parameters["speed"]=3.0;
    ScriptInstance extra;extra.parameters["health"]=100.0;scripts.additional.push_back(extra);
    Scene copy(source);
    auto& changed=copy.getComponent<ScriptComponent>(e);
    changed.parameters["speed"]=7.0;changed.additional.front().parameters["health"]=50.0;
    CHECK(std::get<double>(scripts.parameters.at("speed"))==3.0);
    CHECK(std::get<double>(scripts.additional.front().parameters.at("health"))==100.0);
    REQUIRE(copy.removeComponent<ScriptComponent>(e));
    CHECK(source.hasComponent<ScriptComponent>(e));
    Scene assigned;assigned=source;
    assigned.getComponent<ScriptComponent>(e).additional.clear();
    CHECK(scripts.additional.size()==1);
}
