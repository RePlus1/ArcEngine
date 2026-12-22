#include <Arc/Core/BuildInfo.h>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("ArcCore exposes the milestone version", "[core]")
{
    REQUIRE(Arc::Core::version() == "0.1.2");
}

TEST_CASE("GLM is available through ArcCore", "[dependencies]")
{
    REQUIRE(Arc::Core::dependencyProbe() == 5.0F);
}

#include <Arc/Scene/ComponentRegistry.h>
#include <limits>

TEST_CASE("Runtime component registry validates writes snapshots and isolated registrations", "[core][registry]")
{
    using namespace Arc::Scene;
    ComponentRegistry first, second;
    const auto* transform=first.find("Transform");
    const auto* sprite=first.find("Sprite");
    REQUIRE(transform); REQUIRE(sprite); CHECK(transform==second.find("Transform"));
    CHECK(transform->version==1);
    Scene scene; const auto e=scene.createEntity();
    REQUIRE(sprite->add(scene,e)); CHECK_FALSE(sprite->add(scene,e));
    auto* storage=sprite->write(scene,e);
    const auto snapshot=sprite->capture(storage);
    const auto* size=sprite->findField("size"); REQUIRE(size);
    CHECK(std::get<glm::vec2>(size->defaultValue)==glm::vec2(1));
    CHECK_FALSE(size->write(storage,glm::vec2(-1,2)));
    CHECK_FALSE(size->write(storage,42));
    CHECK(size->read(storage)==size->defaultValue);
    REQUIRE(size->write(storage,glm::vec2(2,3)));
    REQUIRE(sprite->restore(storage,snapshot));
    CHECK(size->read(storage)==size->defaultValue);
    auto invalid=scene.getComponent<SpriteComponent>(e);invalid.alphaCutoff=2;
    CHECK_FALSE(sprite->restore(storage,std::any(invalid)));
    CHECK_FALSE(sprite->restore(storage,std::any(TransformComponent{})));
    REQUIRE(sprite->remove(scene,e)); CHECK_FALSE(sprite->read(scene,e));
    CHECK_FALSE(transform->remove(scene,e));
    auto* t=transform->write(scene,e);
    REQUIRE(transform->findField("quaternion")->write(t,glm::vec4(0,0,2,2)));
    CHECK_FALSE(transform->findField("quaternion")->write(t,glm::vec4(0)));
    CHECK_FALSE(transform->findField("translation3D")->write(t,glm::vec3(std::numeric_limits<float>::infinity())));
    std::string error;
    auto project=*sprite; project.id="project.Test";
    REQUIRE(first.registerProject(project,error)); CHECK(error.empty());
    const auto* stable=first.find("project.Test"); REQUIRE(stable);
    CHECK_FALSE(second.find("project.Test"));
    CHECK_FALSE(first.registerProject(project,error)); CHECK_FALSE(error.empty());
    project.id="project.Other"; REQUIRE(first.registerProject(project,error));
    CHECK(stable==first.find("project.Test"));
    project.id="Transform"; CHECK_FALSE(first.registerProject(project,error));
    project.id="project.Bad";project.version=0;CHECK_FALSE(first.registerProject(project,error));
    project.version=1;project.fields.push_back(project.fields.front());
    CHECK_FALSE(first.registerProject(project,error));CHECK_FALSE(first.find("project.Bad"));
    project=*sprite;project.id="project.BadType";project.fields.front().defaultValue=1;
    CHECK_FALSE(first.registerProject(project,error));
    REQUIRE(scene.destroyEntity(e));CHECK_FALSE(sprite->add(scene,e));CHECK_FALSE(sprite->remove(scene,e));
}

#include "Stage9DiagnosticsTests.inl"
#include "FrameProfilerTests.inl"
#include "LightingTests.inl"
#include "LuaRenderTests.inl"
