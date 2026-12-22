#include <Arc/Scripting/ScriptParameterSchema.h>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("Entity references are distinct from asset UUID parameters", "[communication][parameters]")
{
    using namespace Arc;
    auto schema = Scripting::parseScriptParameterSchema(R"(return { parameters = {
        {name='target', type='entity'}, {name='asset', type='asset', default=''}
    } })");
    REQUIRE(schema);
    REQUIRE(schema.declarations.size() == 2);
    CHECK(std::holds_alternative<Scene::EntityReference>(schema.declarations[0].defaultValue));
    CHECK(std::holds_alternative<Core::Uuid>(schema.declarations[1].defaultValue));
    CHECK_FALSE(Scripting::isValidScriptParameterValue(schema.declarations[0], Core::Uuid{}));
    CHECK_FALSE(Scripting::parseScriptParameterSchema("return {parameters={{name='x',type='entity',default=4}}}"));
}

TEST_CASE("Lua parameter declarations preserve types defaults and ranges", "[scripting][parameters]")
{
    const auto schema = Arc::Scripting::parseScriptParameterSchema(R"(
        return {
            parameters = {
                { name = "speed", label = "Move Speed", type = "number", default = 2.5, min = 0, max = 10 },
                { name = "lives", type = "integer", default = 3, min = 1, max = 9 },
                { name = "enabled", type = "boolean", default = true },
                { name = "title", type = "string", default = "Pilot" },
                { name = "direction", type = "vec2", default = { 1, -1 } },
                { name = "texture", type = "asset", asset_type = "Texture", default = "" }
            }
        }
    )");
    REQUIRE(schema);
    REQUIRE(schema.declarations.size() == 6);
    CHECK(schema.declarations[0].displayName == "Move Speed");
    CHECK(std::get<double>(schema.declarations[0].defaultValue) == 2.5);
    CHECK(schema.declarations[0].minimum == 0.0);
    CHECK(schema.declarations[0].maximum == 10.0);
    CHECK(std::get<std::int64_t>(schema.declarations[1].defaultValue) == 3);
    CHECK(schema.declarations[5].assetType
        == Arc::Scripting::ScriptParameterAssetType::Texture);
}

TEST_CASE("Lua parameter declarations reject invalid contracts", "[scripting][parameters]")
{
    CHECK_FALSE(Arc::Scripting::parseScriptParameterSchema(R"(
        return { parameters = {
            { name = "speed", type = "number", default = 20, min = 0, max = 10 }
        } }
    )"));
    CHECK_FALSE(Arc::Scripting::parseScriptParameterSchema(R"(
        return { parameters = {
            { name = "same", type = "boolean", default = true },
            { name = "same", type = "boolean", default = false }
        } }
    )"));
    CHECK_FALSE(Arc::Scripting::parseScriptParameterSchema(R"(
        return { parameters = {
            { name = "target", type = "asset", asset_type = "Entity", default = "" }
        } }
    )"));
}
